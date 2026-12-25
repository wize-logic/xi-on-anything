"""The Wii's cuts that rest on the compiler's calling convention.

wii_cuts.WiiCuts inherits AbiCuts. Each cut has its own switch, all on with
XI_TRANSLATE_WII=1:

  XI_RECOMP_ABI    registers across indirect calls, tail jumps and wrapped
                   functions by the calling convention (regs_across_calls.py)
  XI_RECOMP_SAVES  no push of a register whose pop nobody needs: the caller's
                   value stays in g the whole time
  XI_RECOMP_ESP    esp after a direct call from the callee's `ret n`
  XI_RECOMP_RETS   no return address on the guest's stack where only the
                   callee could see it and does not look
  XI_RECOMP_COND   a signed or unsigned compare as one C compare
  XI_RECOMP_X87TOP the x87's control word and top stored only when changed
  XI_RECOMP_INLINE a call of a small function as its code, in the caller's
                   locals (its value: the most instructions, 14 by default)

SAVES, ESP and RETS leave stale bytes on the guest's stack where the game
would have written. Compiled code never reads them. XI_RECOMP_POISON=1
translates a build that checks this as it runs: it puts marked values there
and in every register a callee is said not to read (guest.h RT_POISON_IN).
"""
import re

import regs_across_calls as rc

# jcc, setcc and cmovcc conditions of more than one flag: (local, negated)
CONDS = {'l': ('c_lt', ''), 'ge': ('c_lt', '!'), 'le': ('c_le', ''),
         'g': ('c_le', '!'), 'be': ('c_be', ''), 'a': ('c_be', '!')}
_CTYPE = {1: ('int8_t', 'uint8_t'), 2: ('int16_t', 'uint16_t'),
          4: ('int32_t', 'uint32_t')}
_COMPARES = ('cmp', 'sub')
_LOGIC = ('and', 'or', 'xor', 'test')
_CALL_RE = re.compile(r'REGS_STORE; \w+?_?([0-9a-f]{8})\(g\); REGS_LOAD;')
_RET_ADDR_RE = re.compile(r'esp -= 4; wr32\(esp, 0x[0-9A-F]+u \+ RD\);')
_RET_RE = re.compile(r'(esp \+= \d+;) REGS_STORE; return;')
_LABEL_GOTO_RE = re.compile(r'\bgoto L_([0-9a-f]{8});')
# In a comment: the register and flag passes then take a statement for one
# that may not run (wii_cuts._COND_RE).
_MAY_SKIP = ' /* if */'
_FCW_WRITES = ('g->fcw =', 'fenv_load(', 'frstor(', 'fsave(', 'fenv_store(')


def cond_expr(ins, local):
    """The C compare for local after the flag-setting ins, or None."""
    mn = ins.mnemonic
    size = ins.operands[0].size if ins.operands else 0
    if size not in _CTYPE:
        return None
    s, u = _CTYPE[size]
    op = {'c_lt': '<', 'c_le': '<=', 'c_be': '<='}[local]
    if mn in _COMPARES:
        t = u if local == 'c_be' else s
        return f'({t})a {op} ({t})b'
    if mn in _LOGIC:
        return 'r == 0' if local == 'c_be' else f'({s})r {op} 0'
    if mn in ('inc', 'dec') and local != 'c_be':
        return f'({s})a {op} ' + ('-1' if mn == 'inc' else '1')
    return None


class AbiCuts:
    """The cuts as FunctionTranslator methods."""

    def cut(self, name):
        return getattr(self.ctx, 'abi_cuts', {}).get(name, False)

    # ------------------------------------------------------------ compares

    def fuse_conds(self, infos):
        """Gives each condition of two flags the compare that set them."""
        self.cond_locals = set()
        if not self.cut('cond'):
            return infos
        targets = {t for ins, _, _ in infos for t in self.jump_targets(ins)}
        targets |= set(self.ctx.entries) | self.labels
        infos = list(infos)
        for k, (ins, stmts, falls) in enumerate(infos):
            mn = ins.mnemonic
            cc = next((mn[len(p):] for p in ('cmov', 'set', 'j')
                       if mn.startswith(p) and mn[len(p):] in CONDS), None)
            if cc is None:
                continue
            at = self.cond_setter(infos, k, targets)
            if at is None:
                continue
            local, neg = CONDS[cc]
            expr = cond_expr(infos[at][0], local)
            if expr is None:
                continue
            hit = [s for s in stmts if self.cc_text(cc) in s]
            if len(hit) != 1:
                continue
            setter, text, sfalls = infos[at]
            line = f'{local} = {expr};'
            if line not in text:
                pos = next((q for q, s in enumerate(text)
                            if re.search(r'\buint\d+_t r = ', s)), None)
                if pos is None:
                    continue
                text = text[:pos + 1] + [line] + text[pos + 1:]
                infos[at] = (setter, text, sfalls)
            new = hit[0].replace(self.cc_text(cc), neg + local, 1)
            infos[k] = (ins, [new if s is hit[0] else s for s in stmts],
                        falls)
            self.cond_locals.add(local)
        return infos

    def cond_setter(self, infos, k, targets):
        """The index of the instruction that sets the flags infos[k] reads,
        in the straight line before it, or None."""
        while k > 0:
            ins = infos[k][0]
            prev, stmts, falls = infos[k - 1]
            if ins.address in targets or ins.address in self.ctx.hooks or \
                    not falls or prev.address + prev.size != ins.address:
                return None
            k -= 1
            if self.is_call(prev, ' '.join(stmts)):
                return None
            if self.writes_flags(stmts):
                return k
        return None

    # ------------------------------------------------------------ inlining
    #
    # A call of a small function that calls nothing becomes the function's
    # own statements. They name the same register, flag and x87 locals, so
    # nothing goes through g and the C compiler sees both sides. A register
    # the function saves on the stack goes to a local instead.

    def inline_calls(self, infos, mark='I'):
        """infos with the calls of small functions replaced by their code.
        mark: what its labels start with, I@ in code that is inlined
        itself."""
        if not self.cut('inline'):
            return infos
        out = []
        for ins, stmts, falls in infos:
            m = (_CALL_RE.fullmatch(stmts[-1]) if ins.mnemonic == 'call' and
                 len(stmts) == 2 else None)
            body = None
            if m and ins.address not in self.ctx.hooks:
                body = self.inline_body(int(m.group(1), 16))
            if body:
                text, x87, conds, _ = body
                self.uses_x87 = self.uses_x87 or x87
                self.cond_locals |= conds
                site = f'{mark}{ins.address:08x}_'
                stmts = [s.replace('I@', site) for s in text]
            out.append((ins, stmts, falls))
        return out

    def inline_body(self, target):
        """(statements, uses the x87, compare locals, instructions) of the
        function at target to put at a call of it, or None. Labels start
        with I@, which each call replaces."""
        cache = self.ctx.__dict__.setdefault('inline_bodies', {})
        if target not in cache:
            cache[target] = None  # a function that calls itself
            cache[target] = self.make_body(target)
        return cache[target]

    def may_inline(self, target):
        ctx, w = self.ctx, self.walk_of(target)
        return (w is not None and w.level and w.popn is not None and
                not w.ret_seen and target not in ctx.wraps and
                target not in getattr(ctx, 'regs_patched', ()) and
                target not in getattr(ctx, 'flags_entry_live', ()) and
                target not in getattr(ctx, 'flags_keep_ret', ()) and
                self.mat_kind(target) is None)

    def make_body(self, target):
        limit = self.cut('inline')
        if not self.may_inline(target):
            return None
        t = type(self)(self.ctx, target, self.ctx.functions[target])
        saved = set(self.ctx.referenced)
        infos = t.instructions()
        self.ctx.referenced = saved
        if len(infos) > limit or infos[0][0].address != target or any(
                i.address in self.ctx.hooks for i, _, _ in infos):
            return None
        infos = t.inline_calls(t.fuse_conds(infos), 'I@')
        size = sum(t.inlined_size(i, st) for i, st, _ in infos)
        if size > limit:
            return None
        jumps = any(_LABEL_GOTO_RE.search(s) for _, st, _ in infos for s in st)
        if jumps and t.uses_x87 or not self.runs_on(infos):
            return None
        lines = self.body_lines(infos, self.walk_of(target), jumps)
        if lines is None:
            return None
        return lines, t.uses_x87, t.cond_locals, size

    def inlined_size(self, ins, stmts):
        """The instructions an instruction stands for."""
        if ins.mnemonic == 'call' and stmts and stmts[0] == '{ /* inline */':
            return 1 + self.inline_body(ins.operands[0].imm & 0xFFFFFFFF)[3]
        return 1

    @staticmethod
    def runs_on(infos):
        """The instructions follow one another in memory, and the last one
        returns."""
        for (a, _, falls), (b, _, _) in zip(infos, infos[1:]):
            if falls and a.address + a.size != b.address:
                return False
        return infos[-1][0].mnemonic.startswith('ret')

    def body_lines(self, infos, w, jumps):
        """make_body's statements, or None where one leaves the function."""
        keep = {r for r in rc.SAVED4 if w.kept & rc.BIT[r] and
                r not in w.touched and r in w.pushes.values() and
                r in w.pops.values()}
        low = 'esp -= 4;' + (' wr32(esp, 0xDEADC0DEu);'
                             if self.cut('poison') else '')
        out = ['{ /* inline */', low]
        out += [f'uint32_t i_{r} = {r};' for r in sorted(keep)]
        goes = {a for _, st, _ in infos for s in st
                for a in _LABEL_GOTO_RE.findall(s)}
        skip = _MAY_SKIP if jumps else ''
        for k, (ins, stmts, _) in enumerate(infos):
            last = k == len(infos) - 1
            if f'{ins.address:08x}' in goes:
                out.append(f'I@{ins.address:08x}: ;')
            if w.pushes.get(ins.address) in keep:
                stmts = ['esp -= 4;']
            elif w.pops.get(ins.address) in keep:
                r = w.pops[ins.address]
                low = 'esp = ebp; ' if ins.mnemonic == 'leave' else ''
                stmts = [f'{low}esp += 4; {r} = i_{r};']
            stmts = [_RET_RE.sub(r'\1' if last else r'\1 goto I@end;', s)
                     for s in stmts]
            stmts = [_LABEL_GOTO_RE.sub(r'goto I@\1;', s) for s in stmts]
            if any(t in s for s in stmts for t in (
                    'REGS_', 'RT_', 'return;', 'rt_call_indirect')):
                return None
            if stmts:
                out += ['{'] + [s + skip for s in stmts] + ['}']
        if any('goto I@end;' in s for s in out):
            out.append('I@end: ;')
        return out + ['}']

    # ------------------------------------------------------------ calls

    def walk_of(self, target):
        return getattr(self.ctx, 'regs_walks', {}).get(target)

    def keeps_ret(self, target):
        """Whether someone may read the return address of a call of target:
        the function, one it jumps to, or the host."""
        w = self.walk_of(target)
        return w is None or w.ret_seen

    def cut_calls(self, infos):
        """Direct calls without the return address, and with esp computed
        after them."""
        esp, rets = self.cut('esp'), self.cut('rets')
        if not (esp or rets):
            return infos
        out = []
        for ins, stmts, falls in infos:
            m = (_CALL_RE.fullmatch(stmts[-1]) if ins.mnemonic == 'call' and
                 len(stmts) == 2 else None)
            if not m or ins.address in self.ctx.hooks:
                out.append((ins, stmts, falls))
                continue
            t = int(m.group(1), 16)
            first, last = stmts
            back = ins.address + ins.size
            if rets and _RET_ADDR_RE.fullmatch(first) and \
                    not self.keeps_ret(t) and \
                    back not in getattr(self.ctx, 'keep_returns', ()):
                first = 'esp -= 4;' + (' wr32(esp, 0xDEADC0DEu);'
                                       if self.cut('poison') else '')
            w = self.walk_of(t)
            if esp and w is not None and w.level and w.popn is not None:
                last += f' esp += {4 + w.popn};'
                if self.cut('poison'):
                    last += f' RT_POISON_ESP(0x{ins.address:X}u);'
            out.append((ins, [first, last], falls))
        return out

    def esp_known(self, stmt):
        """The call's statement computes esp itself (cut_calls)."""
        return bool(re.search(r'REGS_LOAD; esp \+= \d+;', stmt))

    # ------------------------------------------------------------ saves

    def cut_saves(self, infos, masks, live_after):
        """infos without the pushes that save a register for a pop whose
        value nobody reads. masks: reg_masks' `stored`, the registers put in
        g while they held another value. None when there is none to drop."""
        w = self.walk_of(self.entry)
        if not self.cut('saves') or w is None or not w.level:
            return None
        drop = set()
        for r in rc.SAVED4:
            bit = rc.BIT[r]
            if not w.kept & bit or masks & bit or r in w.touched or \
                    r not in w.pushes.values() or r not in w.pops.values():
                continue
            if all(not live_after.get(a, bit) & bit
                   for a, q in w.pops.items() if q == r):
                drop.add(r)
        if not drop:
            return None
        out = []
        for ins, stmts, falls in infos:
            if w.pushes.get(ins.address) in drop and len(stmts) == 1 and \
                    stmts[0].startswith('{ uint32_t v = '):
                stmts = ['esp -= 4;' + (' wr32(esp, 0xDEAD0BADu);'
                                        if self.cut('poison') else '')]
                self.dropped_saves = getattr(self, 'dropped_saves', 0) + 1
            out.append((ins, stmts, falls))
        return out

    # ------------------------------------------------------------ x87

    def keeps_fcw(self, infos):
        """The function never writes the control word: g has it all along."""
        return self.cut('x87top') and not any(
            w in s for _, st, _ in infos for s in st for w in _FCW_WRITES)

    def cut_fcw(self, infos, out):
        """out without the control word's stores where keeps_fcw."""
        if not self.keeps_fcw(infos):
            return out
        return [s.replace(' g->fcw = (uint16_t)x87_cw;', '')
                .replace('X87_STORE_M(', 'X87_STORE_TOP_M(') for s in out]

    # ------------------------------------------------------------ the check

    def poison(self, line, at):
        """A placed call that marks what its callee must not read, and looks
        for the marks after."""
        if not self.cut('poison'):
            return line
        m = re.search(r'(REGS_STORE_M\(0x[0-9A-F]+u\);.*?)'
                      r'((?:\w+?_?([0-9a-f]{8})|rt_call_indirect)'
                      r'\(g(?:, t)?\);)(.*?REGS_LOAD_M)', line)
        if not m or 'RT_SETJMP' in line:
            return line
        dead = 0
        if m.group(3):
            t = int(m.group(3), 16)
            r, w = self.call_regs(t)
            dead = w & ~self.ctx.regs_n.get(t, 0xFF) & ~rc.ESP & 0xFF
        else:
            r, w = self.indirect_regs()
        r = (r | w | rc.ESP) & 0xFF
        return (line[:m.end(1)] + f' {{ RT_POISON_IN(0x{r:X}u); ' +
                m.group(2) + f' RT_POISON_OUT(0x{r:X}u, 0x{at:X}u); ' +
                f'RT_POISON_DEAD(0x{dead:X}u); }}' +
                line[m.start(4):])
