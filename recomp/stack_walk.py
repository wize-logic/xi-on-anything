"""Follows one function's stack, for the Wii's register cuts.

regs_across_calls.py proves what a function gives back unchanged. Its own
walk loses esp at an indirect call and never finds it again. This one, used
with ctx.regs_abi, takes the function for compiled code, whose stack is
level wherever two paths meet and at every return:

  * esp's offset from entry is a number, unknown after an indirect call, or
    in conflict. Unknown gives way to a number where paths meet.
  * The saved registers are a stack of their own: a push of ebx, esi, edi
    or ebp that still holds its entry value adds one, and the pop of the
    last one restores it.

walk() returns a Walk, which wii_cuts.py also reads to drop the saves.
"""
from capstone import x86_const as X

UNKNOWN, CONFLICT = 'unknown', 'conflict'
KEPT = ('ebx', 'esi', 'edi', 'ebp')
STEPS = 200000


class Walk:
    """What the walk found in one function."""

    def __init__(self):
        self.kept = 0  # registers unchanged at every way out, as a mask
        self.pushes = {}  # address of a push that saves a register: register
        self.pops = {}  # address of a pop or leave that restores one: register
        self.touched = set()  # registers whose saved copy is read or written
        self.level = True  # every way out has esp where the entry had it
        self.sp = {}  # esp's offset before each instruction reached
        self.ret_seen = False  # the return address may be read
        self.popn = None  # the function's `ret n` (regs_across_calls.py)


def _meet_sp(a, b):
    if a == b or b == UNKNOWN:
        return a
    return b if a == UNKNOWN else CONFLICT


def _meet_saves(a, b):
    """The saves both stacks agree on, from the bottom. (offset, register);
    offset None: pushed where esp was not known."""
    if a == b:
        return a
    out = []
    for (oa, ra), (ob, rb) in zip(a, b):
        if ra != rb or None not in (oa, ob) and oa != ob:
            break
        out.append((ob if oa is None else oa, ra))
    return tuple(out)


def _is_num(v):
    return isinstance(v, int)


class _State:
    """One path's state: esp, ebp's offset, the saves, the registers that
    still hold their entry value."""
    __slots__ = ('sp', 'bp', 'saves', 'ent')

    def __init__(self, sp, bp, saves, ent):
        self.sp, self.bp, self.saves, self.ent = sp, bp, saves, ent

    def copy(self):
        return _State(self.sp, self.bp, self.saves, self.ent)

    def key(self):
        return self.sp, self.bp, self.saves, self.ent

    def move(self, sp):
        """esp goes up to sp: what was saved under it is gone."""
        self.sp = sp
        if _is_num(sp):
            self.saves = tuple(s for s in self.saves
                               if s[0] is None or s[0] >= sp)

    def meet(self, o):
        return _State(_meet_sp(self.sp, o.sp),
                      self.bp if self.bp == o.bp else None,
                      _meet_saves(self.saves, o.saves), self.ent & o.ent)


class _Walker:
    """The walk over one function of a regs_across_calls.Analysis."""

    def __init__(self, an, e, bits, pops):
        self.an, self.f, self.bits = an, an.fns[e], bits
        self.pops = pops
        self.kinds, self.acc = an.kinds[e], an.acc[e]
        self.w = Walk()
        self.out = (1 << 8) - 1
        self.volatile = sum(bits[r] for r in ('eax', 'ecx', 'edx'))

    def leave_by(self, st, lost):
        """A way out: lost is what the target of a tail jump changes."""
        if st.sp == CONFLICT or _is_num(st.sp) and st.sp != 0:
            self.w.level = False
            self.out = 0
        # A push of a register's entry value that no pop took back was an
        # argument, not a save.
        self.w.touched |= {r for _, r in st.saves}
        self.out &= st.ent & ~lost

    def restore(self, st, a, reg):
        """The pop of reg at a."""
        at = st.sp if _is_num(st.sp) else None
        last = st.saves[-1] if st.saves else (None, None)
        mine = last[1] == reg and None in (last[0], at) or last == (at, reg)
        if reg in self.bits and reg != 'esp':
            st.ent &= ~self.bits[reg]
            if mine:
                st.ent |= self.bits[reg]
                self.w.pops[a] = reg
            elif reg in KEPT:
                self.w.pops.pop(a, None)
        if mine:
            st.saves = st.saves[:-1]
        elif at is not None:
            gone = {r for o, r in st.saves if o == at}
            self.w.touched |= gone
            st.saves = tuple(s for s in st.saves if s[0] != at)

    def set_esp(self, st, ins, ops, reg0):
        """An ordinary instruction that writes esp."""
        mn = ins.mnemonic
        imm = len(ops) == 2 and ops[1].type == X.X86_OP_IMM
        if mn in ('add', 'sub') and reg0 == 'esp' and imm:
            if _is_num(st.sp):
                d = ops[1].imm & 0xFFFFFFFF
                d -= (d & 0x80000000) << 1
                st.move(st.sp + d if mn == 'add' else st.sp - d)
            return
        if mn == 'mov' and reg0 == 'esp' and ops[1].type == X.X86_OP_REG \
                and ins.reg_name(ops[1].reg) == 'ebp' and st.bp is not None:
            st.move(st.bp)
            return
        if mn == 'lea' and reg0 == 'esp' and not ops[1].mem.index:
            base = ins.reg_name(ops[1].mem.base) if ops[1].mem.base else None
            at = {'ebp': st.bp, 'esp': st.sp}.get(base)
            if _is_num(at):
                st.move(at + ops[1].mem.disp)
                return
        if mn == 'and' and reg0 == 'esp':
            st.sp = UNKNOWN
            return
        # Anything else moves the stack in a way this cannot follow.
        st.sp = CONFLICT
        st.saves = ()

    def memory(self, st, ins, ops):
        """Notes an access to a saved register's slot."""
        for op in ops:
            if op.type != X.X86_OP_MEM or op.mem.index:
                continue
            base = ins.reg_name(op.mem.base) if op.mem.base else None
            at = {'ebp': st.bp, 'esp': st.sp}.get(base)
            if not _is_num(at):
                continue
            at += op.mem.disp
            if -max(op.size, 1) < at < 4:
                self.w.ret_seen = True
            if ins.mnemonic == 'lea':
                continue
            hit = {s for s in st.saves if s[0] is not None and
                   s[0] < at + max(op.size, 1) and at < s[0] + 4}
            self.w.touched |= {r for _, r in hit}
            if hit and op is ops[0] and ins.mnemonic not in ('cmp', 'test'):
                st.saves = tuple(s for s in st.saves if s not in hit)

    def ordinary(self, st, ins, a):
        """An instruction that is no call, jump or return."""
        mn, ops = ins.mnemonic, ins.operands
        reg0 = (ins.reg_name(ops[0].reg)
                if ops and ops[0].type == X.X86_OP_REG else None)
        self.memory(st, ins, ops)
        if mn == 'push':
            if _is_num(st.sp):
                st.sp -= 4
            self.w.pushes.pop(a, None)
            if reg0 in KEPT and st.ent & self.bits[reg0] and \
                    reg0 not in (r for _, r in st.saves):
                at = st.sp if _is_num(st.sp) else None
                st.saves += ((at, reg0),)
                self.w.pushes[a] = reg0
        elif mn == 'pop':
            self.restore(st, a, reg0)
            if _is_num(st.sp):
                st.sp += 4
            if reg0 == 'esp':
                st.sp, st.saves = CONFLICT, ()
        elif mn == 'leave':
            if st.bp is not None:
                st.move(st.bp)
            else:
                st.sp = UNKNOWN
                while st.saves and st.saves[-1][1] != 'ebp':
                    st.saves = st.saves[:-1]
            self.restore(st, a, 'ebp')
            if _is_num(st.sp):
                st.sp += 4
            st.bp = None
        else:
            may = self.acc[a][2]
            if may & self.bits['ebp']:
                st.bp = None
                if mn == 'mov' and reg0 == 'ebp' and \
                        ops[1].type == X.X86_OP_REG and \
                        ins.reg_name(ops[1].reg) == 'esp' and _is_num(st.sp):
                    st.bp = st.sp
            if may & self.bits['esp']:
                self.set_esp(st, ins, ops, reg0)
            st.ent &= ~may

    def probe_size(self, a):
        """eax at the call of _chkstk at a, set just before it, or None."""
        for ins in self.f.insns:
            if ins.address + ins.size == a and ins.mnemonic == 'mov' and \
                    ins.operands[1].type == X.X86_OP_IMM and \
                    ins.reg_name(ins.operands[0].reg) == 'eax':
                return ins.operands[1].imm & 0xFFFFFFFF
        return None

    def step(self, st, a):
        """Runs the instruction at a on st. False: the path ends there."""
        an, k = self.an, self.kinds[a]
        hooked = k == ('full',) and a in an.ctx.hooks
        if hooked:
            st.ent &= ~self.volatile
            k = an.under_hook(self.f.entry, a)
        what = k[0] if k is not None else None
        if what == 'ret':
            self.leave_by(st, 0)
            return False
        if what == 'tail':
            self.leave_by(st, an.w_of(k[1]))
            return False
        if what == 'ijmp':
            self.leave_by(st, self.volatile)
            return False
        if what == 'stop':
            return False
        for t in self.f.xtail.get(a, ()):
            self.leave_by(st, an.w_of(t))
        if what == 'full':
            st.ent = 0
        elif what == 'call' and k[1] in an.probes:
            # _chkstk: eax bytes of stack.
            n = self.probe_size(a)
            st.sp = st.sp - n if n and _is_num(st.sp) else UNKNOWN
            st.ent &= ~self.volatile
        elif what == 'call':
            t = an.fns.get(k[1])
            if _is_num(st.sp):
                st.move(st.sp + t.popn if t is not None and
                        t.popn is not None else UNKNOWN)
            st.ent &= ~an.w_of(k[1])
        elif what == 'icall':
            pops = self.pops.get(a)
            if _is_num(st.sp):
                st.move(st.sp + pops if pops is not None else UNKNOWN)
            st.ent &= ~self.volatile
        else:
            self.ordinary(st, self.f.by[a], a)
        if a in self.f.falls:
            self.leave_by(st, an.w_of(self.f.falls[a]))
        return True

    def run(self):
        f = self.f
        seen = {f.entry: _State(0, None, (), (1 << 8) - 1)}
        work = [f.entry]
        steps = 0
        while work:
            steps += 1
            if steps > STEPS:
                self.w.level = False
                return self.w
            a = work.pop()
            st = seen[a].copy()
            if not self.step(st, a):
                continue
            for n in f.succ[a]:
                old = seen.get(n)
                new = st if old is None else old.meet(st)
                if old is None or new.key() != old.key():
                    seen[n] = new.copy()
                    work.append(n)
        # A second pass over the settled states: an early visit may have
        # noted a pop, a touch or a way out that no longer stands.
        self.w = Walk()
        self.out = (1 << 8) - 1
        for a in sorted(seen):
            st = seen[a].copy()
            self.w.sp[a] = st.sp
            self.step(st, a)
        self.w.kept = self.out
        return self.w


def walk(an, e, bits, pops=None):
    """The Walk of the function at e. bits: a register's bit in the masks.
    pops: {indirect call: bytes it takes off the stack}, where a caller has
    a guess to try (tools/wii_xlat_diff.py)."""
    return _Walker(an, e, bits, pops or {}).run()
