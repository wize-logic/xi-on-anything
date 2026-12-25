"""Runs two translations of the game side by side on made-up memory.

  python3 tools/wii_xlat_diff.py --make OLD_DIR XI_RECOMP_ABI=0
  python3 tools/wii_xlat_diff.py OLD_DIR [NEW_DIR] [--runs N] [--only ADDR...]

OLD_DIR and NEW_DIR hold the C recomp.py writes (default for the new one:
generated/wii-all). --make writes one with the cuts to test switched off.

Every function runs from the same registers and memory in both, and must
leave the same registers, x87 and memory (tests/wii/wii_xlat_diff.c). An
indirect call returns made-up values and takes its arguments off the stack.
XI_RECOMP_POISON=1 in the new translation also marks what the cuts say nobody
reads.

A difference is not always a fault: a function that copies a structure with
unset fields copies stale stack bytes, and a NaN's sign depends on the
compiler's operand order. Look at the values before the translation.
"""
import argparse
import collections
import concurrent.futures
import os
import re
import subprocess
import sys
import types
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / 'build/wii/xlat-diff'
TESTS = ROOT / 'tests/wii'
FLAGS = [
    '-U_FORTIFY_SOURCE', '-fno-stack-protector', '-std=gnu11', '-DXI_RD_ZERO',
    '-DRT_GUEST_WINDOW', '-DXI_WII_TRANSLATION', f'-I{ROOT}/runtime',
    f'-I{ROOT}/runtime/portable', f'-I{ROOT}/generated'
]
SLICE = 1000
TRIES = 5  # indirect calls in a function whose pops are varied


def make(out, switches):
    """Translates the client into out with these XI_RECOMP switches."""
    os.environ['XI_TRANSLATE_WII'] = '1'
    os.environ.update(s.split('=', 1) for s in switches)
    sys.path.insert(0, str(ROOT / 'tools'))
    import build  # pylint: disable=import-outside-toplevel
    build.recomp(str(out), ['--all'])


def analysis():
    """regs_across_calls.Analysis of the client, as the Wii build sees it."""
    os.environ['XI_TRANSLATE_WII'] = '1'
    sys.path[:0] = [str(ROOT / 'recomp'), str(ROOT / 'tools')]
    # pylint: disable=import-outside-toplevel
    import build
    import recomp
    import regs_across_calls
    import x86c

    def pairs(name):
        return ','.join(f'{k}={v}' for k, v in build.section(name).items())

    args = types.SimpleNamespace(
        meta=build.META,
        image=build.IMAGE,
        module='',
        hooks=pairs('hooks'),
        wraps=pairs('wraps'),
        patches=(str(ROOT / 'generated/patches.json')
                 if build.BUILD['patches'] else ''),
        keep_returns='')
    prog, _ = recomp.setup(args)
    return prog, regs_across_calls.analyze(prog, x86c.FunctionTranslator)


def args_of(insns, k):
    """The bytes an indirect call at insns[k] takes off the stack: what was
    pushed since the last call or jump, or none where the caller does."""
    if k + 1 < len(insns):
        nxt = insns[k + 1]
        if nxt.mnemonic == 'add' and nxt.op_str.startswith('esp,') or \
                nxt.mnemonic == 'pop' and nxt.op_str == 'ecx':
            return 0
    n = 0
    for ins in reversed(insns[:k]):
        mn = ins.mnemonic
        if mn == 'push':
            n += 4
        elif mn == 'pop':
            n -= 4
        elif mn == 'call' or mn[0] == 'j' or mn.startswith('ret') or \
                'esp,' in ins.op_str and mn in ('add', 'sub', 'mov', 'lea'):
            break
    return max(n, 0)


def fits(an, e, pops, bits):
    """Whether these pops leave the function's stack level all the way."""
    # pylint: disable=import-outside-toplevel
    import stack_walk
    w = stack_walk.walk(an, e, bits, pops)
    return w.level and all(isinstance(v, int) for v in w.sp.values())


def call_sites(an):
    """{return address: bytes} of the indirect calls whose stack is certain
    enough: each takes what was pushed for it, or nothing. Of those choices,
    the first that leaves the function's stack level."""
    # pylint: disable=import-outside-toplevel
    import regs_across_calls
    sites = {}
    for e, f in an.fns.items():
        calls = [a for a, k in an.kinds[e].items() if k == ('icall',)]
        if not calls or f.opaque:
            continue
        saves = set(an.walks[e].pushes)
        insns = [i for i in f.insns if i.address not in saves]
        guess = {
            ins.address: args_of(insns, k)
            for k, ins in enumerate(insns)
            if ins.address in calls
        }
        some = [a for a in calls if guess[a]][:TRIES]
        for n in range(1 << len(some)):
            pops = dict(guess)
            for i, a in enumerate(some):
                if n >> i & 1:
                    pops[a] = 0
            if fits(an, e, pops, regs_across_calls.BIT):
                for a in calls:
                    sites[a + f.by[a].size] = pops[a]
                break
    return sites


def write_facts(gen):
    """The registers each function's callers may read after it, in the
    table's order, and the indirect calls."""
    prog, an = analysis()
    table = (gen / 'table.c').read_text()
    table = table[table.index('const RtEntry rt_table[]'):]
    order = [
        int(a, 16) for a in re.findall(r'\{ (0x[0-9A-F]{8})u, \w+ \},',
                                       table[:table.index('};')])
    ]
    lines = [f'{len(order)}\n']
    for e in order:
        keep = (~an.W[e] | an.needed[e]) & 0xFF | 0x10
        lines.append(f'{e:x} {keep:x}\n')
    sites = call_sites(an)
    lines.append(f'{len(sites)}\n')
    lines += [f'{a:x} {n}\n' for a, n in sorted(sites.items())]
    (OUT / 'facts.txt').write_text(''.join(lines))
    (OUT / 'image.bin').write_bytes(prog.image)
    return order


def shared(gen, name, jobs):
    """One translation as a shared object."""
    out = OUT / name
    out.mkdir(parents=True, exist_ok=True)
    srcs = sorted(gen.glob('*.c')) + [TESTS / 'wii_xlat_diff_glue.c']
    objs = [out / (s.stem + '.o') for s in srcs]

    def one(job):
        src, obj = job
        subprocess.run([
            'gcc', '-O1', '-fPIC', '-w', '-fno-strict-aliasing',
            '-ffp-contract=off'
        ] + FLAGS + [f'-I{gen}', '-c', src, '-o', obj],
                       check=True)

    with concurrent.futures.ThreadPoolExecutor(jobs) as pool:
        list(pool.map(one, zip(srcs, objs)))
    so = OUT / (name + '.so')
    subprocess.run(['gcc', '-shared', '-Wl,-Bsymbolic', '-o', so] + objs +
                   ['-lm'],
                   check=True)
    return so


def main():
    if sys.argv[1:2] == ['--make'] and len(sys.argv) > 2:
        make(Path(sys.argv[2]).resolve(), sys.argv[3:])
        return 0
    ap = argparse.ArgumentParser(description=__doc__.split('\n', 1)[0])
    ap.add_argument('old', type=Path)
    ap.add_argument('new', type=Path, nargs='?',
                    default=ROOT / 'generated/wii-all')
    ap.add_argument('--runs', type=int, default=20)
    ap.add_argument('--jobs', type=int, default=min(os.cpu_count() or 1, 12))
    ap.add_argument('--only', nargs='*', default=[],
                    help='these functions alone (hexadecimal)')
    ap.add_argument('--keep', action='store_true',
                    help='the shared objects and facts of the last run')
    a = ap.parse_args()
    OUT.mkdir(parents=True, exist_ok=True)
    if a.keep:
        head = (OUT / 'facts.txt').read_text().splitlines()
        order = [int(x.split()[0], 16) for x in head[1:int(head[0]) + 1]]
        sos = [OUT / 'old.so', OUT / 'new.so']
    else:
        order = write_facts(a.new.resolve())
        sos = [
            shared(d.resolve(), n, a.jobs)
            for d, n in ((a.old, 'old'), (a.new, 'new'))
        ]
    exe = OUT / 'xlat_diff'
    subprocess.run(['gcc', '-O2', '-Wall', '-Wextra', '-rdynamic'] + FLAGS +
                   ['-o', exe, TESTS / 'wii_xlat_diff.c', '-ldl', '-lpthread'],
                   check=True)
    if a.only:
        spans = [(order.index(int(x, 16)),) * 2 for x in a.only]
        spans = [(lo, lo + 1) for lo, _ in spans]
    else:
        spans = [(lo, min(lo + SLICE, len(order)))
                 for lo in range(0, len(order), SLICE)]

    def run(span):
        r = subprocess.run([exe] + sos + [
            OUT / 'image.bin', OUT / 'facts.txt',
            str(a.runs)
        ] + [str(x) for x in span],
                           capture_output=True,
                           text=True,
                           check=False)
        if r.returncode not in (0, 1):
            raise SystemExit(f'{span}: exit {r.returncode}\n{r.stderr}')
        return r.stdout

    total, lines = collections.Counter(), []
    with concurrent.futures.ThreadPoolExecutor(a.jobs) as pool:
        for text in pool.map(run, spans):
            for line in text.splitlines():
                if line.startswith('total '):
                    for item in line.split()[1:]:
                        k, v = item.split('=')
                        total[k] += int(v)
                else:
                    lines.append(line)
    print('\n'.join(lines))
    print(' '.join(f'{k}={v}' for k, v in total.items()))
    print(f'{len(lines)} of', total['functions'], 'functions differ')
    return 1 if lines else 0


if __name__ == '__main__':
    sys.exit(main())
