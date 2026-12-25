"""Finds which registers cross each call.

A call then stores and reloads only those, and a return stores only those
(runtime/guest.h REGS_PUT and REGS_GET). Most functions read few registers
at entry and give most back unchanged, so storing all eight is wasted work.

For every function f:
  * W(f) is what f may leave changed for its caller: the registers f or
    its callees may write, minus P. P is the set f gives back unchanged on
    every way out, saved by a push and restored by the matching pop. That
    is mostly MSVC's callee-saved esi, edi, ebx and ebp. P comes from the
    stack interpretation below.
  * U(f) is what f may read of what its caller left: registers read on
    some path from entry before they are written (liveness, where a call
    uses what its callee may use). It also includes W(f), because a
    register written on one path but not another goes back as the caller
    left it (REGS_PUT at the return).

A direct call to t stores U(t) and reloads W(t). A return stores W(f). esp
is always in both. Indirect calls and jumps, a tail jump's store, hooks,
cpuid and rdtsc still store and load everything. Both sets are least
fixpoints over the call graph. After a call, a register outside W(t) is the
caller's own local with its value from before.

The stack interpretation tracks:
  * esp's offset from entry, and ebp's when it was set from esp.
  * Stack slots holding a register's entry value (a push of a register
    that still has it), and which registers still hold theirs.

A pop from such a slot restores the register's entry value. A call to t
moves esp by t's `ret n` when all its rets agree. An indirect call makes
esp unknown until `mov esp, ebp`, `lea esp, [ebp+d]` or `leave` sets it
from ebp. Where paths meet, only what they agree on is kept. Only ebx, esi,
edi and ebp count as saved by a push, because MSVC's `push ecx` reserves a
local. A store at a known esp or ebp offset drops the slots it overlaps.

The Wii's cuts (ctx.regs_abi, wii_cuts.py XI_RECOMP_ABI) also rely on the
compiler's calling convention where nothing can be proven:
  * An indirect call or jump takes eax, ecx, edx and esp and changes no
    others. A callee that does read another register at entry is a helper
    that only direct calls reach.
  * A function the host may replace reads and changes what its body does. A
    host hook changes no register the caller keeps, and reads only what its
    function has in use, but for CALLER_HOOKS.
The poison build (guest.h XI_WII_POISON) checks all of it as the game runs.
"""
from capstone import x86_const as X

import stack_walk

REGS = ('eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi')
BIT = {r: 1 << i for i, r in enumerate(REGS)}
ALL = 0xFF
ESP = BIT['esp']
# The arithmetic flags' bit in REGS_PUT/REGS_GET masks. flags_across_calls.py
# decides when they cross.
FLAGS_BIT = 0x100

SAVED4 = ("ebx", "esi", "edi", "ebp")
SUB = {}
for r in REGS:
    SUB[r] = (r, 32)
for r16, r in (('ax', 'eax'), ('cx', 'ecx'), ('dx', 'edx'), ('bx', 'ebx'), ('sp', 'esp'), ('bp', 'ebp'),
               ('si', 'esi'), ('di', 'edi')):
    SUB[r16] = (r, 16)
for r8, r in (('al', 'eax'), ('ah', 'eax'), ('cl', 'ecx'), ('ch', 'ecx'), ('dl', 'edx'), ('dh', 'edx'),
              ('bl', 'ebx'), ('bh', 'ebx')):
    SUB[r8] = (r, 8)

# What an indirect call takes and may change, by the calling convention.
VOLATILE = BIT['eax'] | BIT['ecx'] | BIT['edx'] | ESP
KEPT4 = ALL & ~VOLATILE

# Hooks at a function's first instruction that read their caller's
# registers (host/host64.c cull_test_hook).
CALLER_HOOKS = ('cull_test', 'cull_test2')

EXIT_MN = ('ret', 'retn', 'int3', 'hlt', 'ud2')


def cleared(ins):
    """The register an instruction sets with no use of its value, or None:
    xor r, r and sub r, r (0), sbb r, r (the carry), or r, -1."""
    ops = ins.operands
    if len(ops) != 2 or ops[0].type != X.X86_OP_REG:
        return None
    reg = SUB.get(ins.reg_name(ops[0].reg), (None,))[0]
    if reg is None or reg not in SAVED4 and ops[0].size != 4:
        return None
    if ins.mnemonic in ('xor', 'sub', 'sbb'):
        same = ops[1].type == X.X86_OP_REG and ops[1].reg == ops[0].reg
        return reg if same else None
    if ins.mnemonic == 'or' and ops[1].type == X.X86_OP_IMM and \
            ops[1].imm & 0xFFFFFFFF == 0xFFFFFFFF and ops[0].size == 4:
        return reg
    return None


def access(ins, abi=False):
    """Returns (uses, must_writes, may_writes) for an ordinary instruction.

    Each is a mask of the eight registers. ALL when unknown. abi: a register
    set whatever it held is not used, and a write of bl counts as one of all
    of ebx. Compiled code never reads what the caller left in the rest.
    """
    try:
        rd, wr = ins.regs_access()
    except Exception:
        return ALL, 0, ALL
    uses = kill = may = 0
    for r in rd:
        s = SUB.get(ins.reg_name(r))
        if s:
            uses |= BIT[s[0]]
    for r in wr:
        s = SUB.get(ins.reg_name(r))
        if s:
            may |= BIT[s[0]]
            if s[1] == 32:
                kill |= BIT[s[0]]
            elif abi and BIT[s[0]] & KEPT4:
                kill |= BIT[s[0]]
            else:
                uses |= BIT[s[0]]  # a partial write keeps the rest: the old value is used
    if abi and cleared(ins):
        uses &= ~BIT[cleared(ins)]
    return uses, kill, may


class Fn:
    __slots__ = ('entry', 'insns', 'by', 'succ', 'calls', 'tails', 'popn',
                 'own_may', 'opaque', 'xtail', 'lost', 'falls')


def describe(ctx, entry, translator):
    """Returns the function's instructions and edges from x86c's decoding."""
    t = translator(ctx, entry, ctx.functions[entry])
    t.decode()
    f = Fn()
    f.entry = entry
    f.insns = t.insns
    f.by = {i.address: i for i in t.insns}
    f.succ = {}
    f.calls = set()
    f.tails = set()
    # A conditional jump's targets in other functions, which the translation
    # emits as `f_x(g); return;`.
    f.xtail = {}
    # {instruction: the function it runs on into}, only with regs_abi
    f.falls = {}
    f.lost = False  # a jump to an address in no function
    f.opaque = entry in getattr(ctx, 'wraps', {})
    pops = set()
    for ins in t.insns:
        mn = ins.mnemonic
        nxt = ins.address + ins.size
        s = [x for x in t.jump_targets(ins) if x in t.addrs]
        falls = not (mn in EXIT_MN or mn.startswith('ret') or mn == 'jmp')
        if falls and nxt in t.addrs:
            s.append(nxt)
        elif falls and nxt in ctx.entries and getattr(ctx, 'regs_abi', False):
            f.falls[ins.address] = nxt
            f.tails.add(nxt)
        f.succ[ins.address] = s
        if mn == 'call' and ins.operands and ins.operands[0].type == X.X86_OP_IMM:
            tg = ins.operands[0].imm & 0xFFFFFFFF
            if tg != nxt and tg in ctx.entries:
                f.calls.add(tg)
        if mn != 'call' and ins.address not in ctx.hooks:
            out = [x for x in t.jump_targets(ins) if x not in t.addrs]
            for tg in out:
                if tg in ctx.entries:
                    f.tails.add(tg)
                else:
                    f.lost = True
            if out and mn != 'jmp':
                f.xtail[ins.address] = out
        if mn.startswith('ret'):
            pops.add(ins.operands[0].imm if ins.operands else 0)
        if ins.address in ctx.hooks:
            f.opaque = True
    f.popn = pops.pop() if len(pops) == 1 else None
    return f


def kind(ctx, f, ins):
    """Classifies an instruction.

    Returns:
        ('call', t), ('icall',), ('tail', t), ('ijmp',), ('full',),
        ('ret',), ('stop',), or None for an ordinary instruction.
    """
    mn = ins.mnemonic
    nxt = ins.address + ins.size
    if ins.address in ctx.hooks:
        return ('full',)
    if mn == 'call':
        op = ins.operands[0]
        if op.type == X.X86_OP_IMM:
            tg = op.imm & 0xFFFFFFFF
            if tg == nxt:
                return None  # call $+5: a push
            return ('call', tg) if tg in ctx.entries else ('stop',)
        return ('icall',)
    if mn == 'jmp':
        op = ins.operands[0]
        if op.type == X.X86_OP_IMM:
            tg = op.imm & 0xFFFFFFFF
            if tg in f.by:
                return None
            return ('tail', tg) if tg in ctx.entries else ('stop',)
        return None if ins.address in ctx.switches else ('ijmp',)
    if mn in ('cpuid', 'rdtsc'):
        return ('full',)
    if mn.startswith('ret'):
        return ('ret',)
    if mn in EXIT_MN:
        return ('stop',)
    return None


class Analysis:
    def __init__(self, ctx, translator):
        self.ctx = ctx
        self.abi = getattr(ctx, 'regs_abi', False)
        self.fns = {}
        for e in ctx.functions:
            try:
                self.fns[e] = describe(ctx, e, translator)
            except Exception:
                pass
        self.W = {e: 0 for e in self.fns}
        self.U = {e: 0 for e in self.fns}
        self.save_push = {}
        # Registers a function's callers read after it returns, with abi.
        # eax always: any function may be called from the host. The kept
        # registers always too: a function not proven to keep one may be
        # called through a pointer, where the caller counts on it.
        self.needed = {}
        if self.abi:
            taken = getattr(ctx, 'address_taken', None)
            for e in self.fns:
                wide = taken is None or e in taken
                self.needed[e] = BIT['eax'] | KEPT4 | wide * BIT['edx']
        self.asked = set()  # functions whose `needed` grew
        # U with an indirect call reading only its operand: what is read for
        # certain. An indirect call may take ecx or edx, but never what an
        # earlier call left there, so `needed` comes from this one.
        self.sure = {e: ALL if e in getattr(ctx, 'regs_patched', ()) else 0
                     for e in self.fns}
        self.walks = {}  # {entry: stack_walk.Walk}, with abi
        # _chkstk, which moves its caller's stack
        self.probes = {e for e, f in self.fns.items() if any(
            (i.mnemonic, i.op_str) in (('mov', 'esp, ecx'),
                                       ('xchg', 'eax, esp'))
            for i in f.insns) and f.insns[-1].mnemonic.startswith('ret')}
        if self.abi:
            self.settle_pops()
        self.kinds = {e: {i.address: kind(ctx, f, i) for i in f.insns} for e, f in self.fns.items()}
        self.acc = {
            e: {i.address: access(i, self.abi) for i in f.insns}
            for e, f in self.fns.items()
        }
        for e, f in self.fns.items():
            f.own_may = 0
            for a, k in self.kinds[e].items():
                f.own_may |= self.may_of(e, a, k)
            if self.abi:
                # Patched functions stay opaque: their variants may differ.
                f.opaque = e in getattr(ctx, 'regs_patched', ())
            if f.opaque:
                self.W[e] = self.U[e] = ALL

    def settle_pops(self):
        """Gives a function that leaves by a tail jump its target's `ret n`."""
        again = True
        while again:
            again = False
            for f in self.fns.values():
                if f.popn is not None or f.lost or \
                        any(i.mnemonic.startswith('ret') for i in f.insns):
                    continue
                pops = {self.fns[t].popn if t in self.fns else None
                        for t in f.tails}
                if len(pops) == 1 and None not in pops:
                    f.popn = pops.pop()
                    again = True

    def may_of(self, e, at, k):
        """The registers the instruction itself may write."""
        if k is None or k[0] in ('call', 'tail', 'ret'):
            return self.acc[e][at][2]
        if self.abi and k[0] in ('icall', 'ijmp'):
            return VOLATILE
        if self.abi and k[0] == 'full' and at in self.ctx.hooks:
            return VOLATILE | self.acc[e][at][2]
        if self.abi and k[0] == 'stop':
            return 0
        return ALL

    def w_of(self, t):
        return self.W.get(t, ALL)

    def u_of(self, t):
        return self.U.get(t, ALL)

    # ---------------------------------------------------------------- may-write, less the preserved
    def preserved(self, e):
        """Returns P: the registers f gives back unchanged on every exit."""
        if self.abi:
            w = self.walks[e] = stack_walk.walk(self, e, BIT)
            self.save_push[e] = {a for a, r in w.pushes.items()
                                 if BIT[r] & w.kept}
            return w.kept
        f = self.fns[e]
        ks = self.kinds[e]
        # State per address: (sp, ebp_off, slots, entry_regs, saved). slots
        # is a frozenset of (offset, reg). entry_regs masks registers still
        # holding their entry value. Missing means unreached.
        st = {f.entry: (0, None, frozenset(), ALL, 0)}
        work = [f.entry]
        out = ALL
        seen_exit = False
        steps = 0
        # Pushes of a register that still holds its entry value. The liveness
        # pass does not count these as uses when the register is preserved.
        saves = set()
        while work:
            steps += 1
            if steps > 200000:
                return 0
            a = work.pop()
            ins = f.by[a]
            sp, bo, slots, ent, saved = st[a]
            k = ks[a]
            mn = ins.mnemonic
            ops = ins.operands
            nsp, nbo, nslots, nent, nsaved = sp, bo, set(slots), ent, saved
            if k is not None and k[0] == 'ret':
                seen_exit = True
                out &= ent if sp == 0 or sp is None else 0
                continue
            if k is not None and k[0] == 'tail':
                seen_exit = True
                out &= (ent & ~self.w_of(k[1])) if sp == 0 or sp is None else 0
                continue
            if k is not None and k[0] in ('ijmp',):
                seen_exit = True
                out = 0
                continue
            if k is not None and k[0] == 'stop':
                continue
            for t in f.xtail.get(a, ()):
                seen_exit = True
                out &= (ent & ~self.w_of(t)) if sp == 0 or sp is None else 0
            if k is not None and k[0] == 'full':
                nent = 0
            elif k is not None and k[0] == 'call':
                pn = self.fns[k[1]].popn if k[1] in self.fns else None
                nsp = None if sp is None or pn is None else sp + pn
                nent &= ~self.w_of(k[1])
            elif k is not None and k[0] == 'icall':
                # An indirect callee keeps the callee-saved registers, like
                # any compiled function or runtime shim. How much stack it
                # pops is unknown.
                nsp = None
                nent &= ~(BIT['eax'] | BIT['ecx'] | BIT['edx'])
            else:
                # Stack instructions.
                reg0 = ins.reg_name(ops[0].reg) if ops and ops[0].type == X.X86_OP_REG else None
                if mn == 'push':
                    nsp = None if sp is None else sp - 4
                    if nsp is not None:
                        nslots = {s for s in nslots if s[0] != nsp}
                        # Only the callee-saved four. MSVC's `push ecx` (or
                        # eax, edx) reserves a local that is written before
                        # its pop. The console check found 32 calls whose
                        # callee changed ecx this way.
                        if reg0 in SAVED4 and ent & BIT[reg0]:
                            nslots.add((nsp, reg0))
                            nsaved |= BIT[reg0]
                            saves.add(a)
                elif mn == 'pop' and reg0 in BIT and reg0 != 'esp':
                    if sp is not None and (sp, reg0) in slots:
                        nent |= BIT[reg0]
                    elif sp is None and saved & BIT[reg0] and reg0 in ('ebx', 'esi', 'edi', 'ebp'):
                        # esp was lost to an indirect call. This is the
                        # epilogue's pop of what the prologue saved.
                        nent |= BIT[reg0]
                    else:
                        nent &= ~BIT[reg0]
                    nsp = None if sp is None else sp + 4
                    if sp is not None:
                        nslots = {s for s in nslots if s[0] != sp}
                elif mn == 'pop':
                    nsp = None if sp is None else sp + 4
                    if not (reg0 in (None,) or reg0 in BIT):
                        pass
                    if reg0 == 'esp':
                        nsp = None
                elif mn == 'leave':
                    nsp = None if bo is None else bo + 4
                    if bo is not None and (bo, 'ebp') in slots:
                        nent |= BIT['ebp']
                    elif saved & BIT['ebp'] and bo is not None:
                        # ebp was pushed at bo, with mov ebp, esp right after.
                        nent |= BIT['ebp']
                    else:
                        nent &= ~BIT['ebp']
                else:
                    uses, kill, may = self.acc[e][a]
                    if may & ESP:
                        nsp = None
                        if mn in ('add', 'sub') and reg0 == 'esp' and len(ops) == 2 and ops[1].type == X.X86_OP_IMM \
                                and sp is not None:
                            d = ops[1].imm & 0xFFFFFFFF
                            d = d - (1 << 32) if d & 0x80000000 else d
                            nsp = sp + d if mn == 'add' else sp - d
                        elif mn == 'mov' and reg0 == 'esp' and ops[1].type == X.X86_OP_REG and \
                                ins.reg_name(ops[1].reg) == 'ebp':
                            nsp = bo
                        elif mn == 'lea' and reg0 == 'esp' and ops[1].type == X.X86_OP_MEM and \
                                ops[1].mem.index == 0 and ops[1].mem.segment == 0:
                            base = ins.reg_name(ops[1].mem.base) if ops[1].mem.base else None
                            if base == 'ebp' and bo is not None:
                                nsp = bo + ops[1].mem.disp
                            elif base == 'esp' and sp is not None:
                                nsp = sp + ops[1].mem.disp
                    if may & BIT['ebp']:
                        nbo = None
                        if mn == 'mov' and reg0 == 'ebp' and ops[1].type == X.X86_OP_REG and \
                                ins.reg_name(ops[1].reg) == 'esp':
                            nbo = sp
                    nent &= ~may
                    # A store at a known offset into a slot means the slot no
                    # longer holds the saved register.
                    if ops and ops[0].type == X.X86_OP_MEM and mn not in ('cmp', 'test') and ops[0].mem.index == 0:
                        base = ins.reg_name(ops[0].mem.base) if ops[0].mem.base else None
                        at = (sp + ops[0].mem.disp if base == 'esp' and sp is not None else
                              bo + ops[0].mem.disp if base == 'ebp' and bo is not None else None)
                        if at is not None:
                            n = max(ops[0].size, 1)
                            nslots = {s for s in nslots if not (s[0] < at + n and at < s[0] + 4)}
                        elif base in ('esp', 'ebp'):
                            nslots = set()
            if k is None and mn in ('push', 'pop', 'leave'):
                if mn == 'leave':
                    nbo = None
                # push and pop change nothing else among the eight but esp.
                # pop's register is handled above.
            if nsp is None:
                nslots = set()
            s2 = (nsp, nbo, frozenset(nslots), nent, nsaved)
            for n in f.succ[a]:
                old = st.get(n)
                if old is None:
                    st[n] = s2
                    work.append(n)
                else:
                    m = (old[0] if old[0] == s2[0] else None, old[1] if old[1] == s2[1] else None,
                         old[2] & s2[2] if old[0] == s2[0] else frozenset(), old[3] & s2[3], old[4] & s2[4])
                    if m != old:
                        st[n] = m
                        work.append(n)
        p = out if seen_exit else ALL
        self.save_push[e] = {a for a in saves if BIT.get(self.fns[e].by[a].reg_name(self.fns[e].by[a].operands[0].reg), 0) & p
                             & ~ESP}
        return p

    def final_walks(self):
        """{entry: Walk} with what the cuts need beyond the walk: popn, and
        ret_seen, whether the return address may be read by the function, by
        one it jumps to, or by the host."""
        for e, f in self.fns.items():
            w = self.walks.get(e) or stack_walk.walk(self, e, BIT)
            self.walks[e] = w
            w.popn, w.sp = f.popn, {}
            w.ret_seen |= f.opaque or f.lost or not w.level or \
                e in self.probes or e in self.ctx.hooks or \
                e in self.ctx.wraps or \
                e in getattr(self.ctx, 'setjmp', ()) or any(
                    k is not None and k[0] == 'ijmp'
                    for k in self.kinds[e].values())
            # A wrap's handler leaves esp as the function would.
            w.level = w.level and not f.opaque and e not in self.probes
        again = True
        while again:
            again = False
            for e, f in self.fns.items():
                w = self.walks[e]
                for t in f.tails:
                    o = self.walks.get(t)
                    if not w.ret_seen and (o is None or o.ret_seen):
                        w.ret_seen = again = True
                    if w.level and (o is None or not o.level or
                                    o.popn != w.popn):
                        w.level, again = False, True
        return self.walks

    def under_hook(self, e, at):
        """kind() of a hooked instruction without its hook."""
        hooks, self.ctx.hooks = self.ctx.hooks, {}
        try:
            return kind(self.ctx, self.fns[e], self.fns[e].by[at])
        finally:
            self.ctx.hooks = hooks

    def may_write(self, e):
        f = self.fns[e]
        m = f.own_may
        if self.abi and e in getattr(self.ctx, 'wraps', {}):
            m |= VOLATILE
        for t in f.calls:
            m |= self.w_of(t)
        for t in f.tails:
            m |= self.w_of(t)
        if f.lost:
            m |= ALL
        for a, k in self.kinds[e].items():
            if k is not None and k[0] in ('icall', 'ijmp', 'full'):
                m |= self.may_of(e, a, k)
        return (m & ~self.preserved(e)) | ESP

    def need(self, t, regs):
        """A caller of t reads regs after it returns."""
        regs &= self.w_of(t)
        if regs & ~self.needed.get(t, ALL):
            self.needed[t] |= regs
            self.asked.add(t)

    def reads(self, t, sure):
        """u_of, or the sure reads."""
        return self.sure.get(t, ALL) if sure else self.u_of(t)

    def jump_past(self, f, t, sure):
        """What is live where f jumps to the function t: what t reads, and
        what f's callers read that t leaves as it was."""
        past = self.needed[f.entry] & self.W[f.entry] & ~self.w_of(t)
        return self.reads(t, sure) | past

    def live_past(self, k, at, f, out, sure):
        """What is live before a call, jump out or return, with abi."""
        takes = ESP if sure else VOLATILE
        if k[0] == 'call':
            return self.reads(k[1], sure) | (out & ~self.w_of(k[1])) | ESP
        if k[0] == 'icall':
            return self.acc[f.entry][at][0] | (out & ~VOLATILE) | takes
        if k[0] == 'ijmp':
            return self.acc[f.entry][at][0] | takes
        if k[0] == 'tail':
            return self.jump_past(f, k[1], sure) | ESP
        if k[0] == 'ret':
            return ESP | (self.needed[f.entry] & self.W[f.entry])
        if k[0] == 'full' and at in self.ctx.hooks and \
                self.ctx.hooks[at] not in CALLER_HOOKS:
            li = self.acc[f.entry][at][0] | out | VOLATILE
            under = self.under_hook(f.entry, at)
            if under is not None and under[0] in ('call', 'tail'):
                li |= self.reads(under[1], sure)
            return li
        return 0 if k[0] == 'stop' else ALL

    # ---------------------------------------------------------------- uses at the entry
    def uses(self, e, sure=False):
        f = self.fns[e]
        ks = self.kinds[e]
        saves = self.save_push.get(e, set())
        live = {a: 0 for a in f.by}
        order = [i.address for i in reversed(f.insns)]
        changed = True
        rounds = 0
        while changed and rounds < 50:
            changed = False
            rounds += 1
            for a in order:
                k = ks[a]
                out = 0
                for n in f.succ[a]:
                    out |= live[n]
                if a in f.falls:
                    out |= self.jump_past(f, f.falls[a], sure)
                if k is None:
                    u, kill, _ = self.acc[e][a]
                    if a in saves:
                        # Saving a register it gives back does not need the
                        # caller's value. A stale one goes back unstored, and
                        # the caller keeps its own.
                        u &= ~BIT[f.by[a].reg_name(f.by[a].operands[0].reg)]
                    li = u | (out & ~kill)
                    if a in f.xtail and self.abi:
                        for t in f.xtail[a]:
                            li |= self.jump_past(f, t, sure)
                    elif a in f.xtail:
                        # A conditional tail jump stores everything.
                        li = ALL
                elif self.abi:
                    li = self.live_past(k, a, f, out, sure)
                elif k[0] == 'call':
                    li = self.u_of(k[1]) | self.w_of(k[1]) | out | ESP
                elif k[0] in ('icall', 'ijmp', 'full', 'tail'):
                    li = ALL
                elif k[0] == 'ret':
                    li = ESP
                else:
                    li = 0
                if li != live[a]:
                    live[a] = li
                    changed = True
        if self.abi and sure:
            for a, k in ks.items():
                under = (self.under_hook(e, a) if k is not None and
                         k[0] == 'full' else k)
                if under is not None and under[0] == 'call':
                    out = 0
                    for n in f.succ[a]:
                        out |= live[n]
                    if a in f.falls:
                        out |= self.jump_past(f, f.falls[a], sure)
                    self.need(under[1], out)
            for t in f.tails:
                self.need(t, self.needed[e])
        return live.get(f.entry, ALL) | ESP

    # ---------------------------------------------------------------- the fixpoint
    def run(self):
        callers = {e: set() for e in self.fns}
        for e, f in self.fns.items():
            for t in f.calls | f.tails:
                if t in callers:
                    callers[t].add(e)
        work = set(self.fns)
        n = 0
        while work:
            e = work.pop()
            n += 1
            if self.fns[e].opaque:
                # Its patched variants are not looked at: they may read all.
                for t in self.fns[e].calls | self.fns[e].tails if self.abi \
                        else ():
                    self.need(t, ALL)
                work |= self.asked
                self.asked = set()
                continue
            w, u = self.may_write(e), self.uses(e)
            w |= self.W[e]
            if self.abi:
                sure = self.uses(e, True) | self.sure[e]
                if sure != self.sure[e]:
                    self.sure[e] = sure
                    work |= callers[e]
                u |= sure
                work |= self.asked
                self.asked = set()
            else:
                u |= w
            u |= self.U[e]
            if w != self.W[e] or u != self.U[e]:  # the joins, so a pass giving less can't loop forever
                self.W[e], self.U[e] = w, u
                work |= callers[e]
                work.add(e)
        return n


    def dirtied(self):
        """Returns D(f) for every function.

        D(f) is the registers f or its callees may store into the guest
        (via a call's REGS_PUT or a REGS_STORE) while holding a value they
        later restore. Example: a register saved by a push, put in for a
        call, then restored by the pop. A return stores these too, with
        their entry values, so the guest's registers are right after every
        return. Indirect callers and host callbacks load them all. On the
        console, the CRT's initializer loop (`call eax`) got an
        initializer's inner esi back without this.
        """
        D = {e: 0 for e in self.fns}
        callers = {e: set() for e in self.fns}
        for e, f in self.fns.items():
            for t in f.calls:
                if t in callers:
                    callers[t].add(e)
        own = {}
        for e, f in self.fns.items():
            m = 0
            if f.opaque:
                m = ALL
            for t in f.calls:
                m |= self.w_of(t) | self.u_of(t)
            for k in self.kinds[e].values():
                if k is not None and k[0] in ('icall', 'full', 'stop'):
                    m = ALL
            own[e] = m & ALL
        work = set(self.fns)
        while work:
            e = work.pop()
            m = own[e]
            for t in self.fns[e].calls:
                m |= D.get(t, ALL)
            m |= D[e]
            if m != D[e]:
                D[e] = m
                work |= callers[e]
        return D


def analyze(ctx, translator):
    """Sets ctx.regs_w, ctx.regs_u and ctx.regs_d, each {entry: mask}."""
    a = Analysis(ctx, translator)
    a.run()
    ctx.regs_w, ctx.regs_u, ctx.regs_n = a.W, a.U, a.needed
    ctx.regs_d = a.D = a.dirtied()
    if a.abi:
        ctx.regs_walks = a.final_walks()
    return a


if __name__ == '__main__':
    import json
    import sys
    import os
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import recomp
    import x86c
    ctx = recomp.Program(json.load(open(sys.argv[1])), sys.argv[2])
    a = analyze(ctx, x86c.FunctionTranslator)
    pc = lambda m: bin(m & 0xFF).count('1')
    ws = [pc(w) for w in a.W.values()]
    us = [pc(u) for u in a.U.values()]
    print('%d functions; registers a call reloads (W): %.2f on average (of 8); stores (U): %.2f'
          % (len(ws), sum(ws) / len(ws), sum(us) / len(us)))
