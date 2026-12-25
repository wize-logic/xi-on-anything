#!/usr/bin/env python3
"""Finds byte order mistakes in what the game writes for Direct3D.

  python3 tests/wii/upload_hash_diff.py native.log ppc.log

Run the same scene with host64_native and host64_ppc (tools/build_wii.py
be-game), each with FFXI_UPLOAD_HASH=1. Every picture and shape the game
writes is a line of its log, and the game's memory is little-endian in both.
Something only one run has is either work that depends on the time, like text
and the moving crowd, or a mistake. So the report counts by kind and size:
a mistake shows as a whole kind with nothing in common.
"""
import collections
import re
import sys

LINE = re.compile(r'\[upload\] (\w) (\d+) (\d+) ([0-9a-f]{8}) (\d+) '
                  r'([0-9a-f]{8})')


def read(path):
    """The log's uploads: the hashes by kind, size and format."""
    out = collections.defaultdict(set)
    with open(path, encoding='utf-8', errors='replace') as f:
        for m in LINE.finditer(f.read()):
            kind = m[1] if m[1] != 'T' else f'T {m[2]}x{m[3]} {m[4]}'
            out[kind].add(m[6])
    return out


def compare(a, b):
    """Rows of kind, both, only in a, only in b; the least shared first."""
    rows = []
    for kind in sorted(set(a) | set(b)):
        both = len(a[kind] & b[kind])
        rows.append((both / max(1, min(len(a[kind]), len(b[kind]))), kind,
                     both, len(a[kind] - b[kind]), len(b[kind] - a[kind])))
    return sorted(rows)


def main():
    """The command line."""
    a, b = read(sys.argv[1]), read(sys.argv[2])
    print(' shared  same  only 1  only 2  kind')
    for share, kind, both, one, two in compare(a, b):
        if one or two:
            print(f'{share:6.0%} {both:6} {one:7} {two:7}  {kind}')
    print('identical kinds:', sum(not (r[3] or r[4]) for r in compare(a, b)))


if __name__ == '__main__':
    main()
