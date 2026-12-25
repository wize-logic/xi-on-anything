#!/usr/bin/env python3
"""Where a played session's time went, from the "[pc]" lines of its log.

  python3 tools/wii_play_profile.py host64.log --elf GAME.elf
      [--zone 230] [--from S] [--to S] [--top 40] [--callers NAME]

The Wii's game writes those lines when FFXI_WII_PLAY_PROFILE=<hz> is set
(platforms/wii/play_profile.c). The ELF must be the build that was played. The
report gives milliseconds a frame by function, for all of play and for its
slowest and fastest quarter of five-second windows.
--callers lists who called one function.
"""
import argparse
import bisect
import collections
import re
import subprocess
import sys

NM = '/opt/devkitpro-libogc-3.1.0/devkitPPC/bin/powerpc-eabi-nm'
SAMPLE = re.compile(r' ([a-z?])([0-9a-f]{6})([0-9a-f]{6})')
BEAT = re.compile(r'\[beat\] (\d+)s: \d+ frames \(\+(\d+)\)')
ZONE = re.compile(r'\[zone-fps\] visit=\d+ zone=(\d+)')
HZ = re.compile(r'\[pc\] play profile: (\d+) samples')


def address(code):
    """A sample's address from its six digits."""
    if code >= 0x800000:
        return 0x7F000000 + ((code - 0x800000) << 2)
    return 0x80000000 + (code << 2)


class Names:
    """The functions of an ELF by address."""

    def __init__(self, elf, nm=NM):
        out = subprocess.run([nm, '-n', elf],
                             capture_output=True,
                             text=True,
                             check=True).stdout
        self.at, self.name = [], []
        for line in out.splitlines():
            part = line.split()
            if len(part) >= 3 and part[1] in 'tTwW':
                self.at.append(int(part[0], 16))
                self.name.append(part[2])

    def of(self, addr):
        """The function that holds an address."""
        if 0x7F000000 <= addr < 0x80000000 and self.at[0] < 0x7F000000:
            addr -= 0x5F000000  # an older program's paged code region
        i = bisect.bisect_right(self.at, addr) - 1
        return self.name[i] if i >= 0 else f'{addr:08x}'


def windows(lines):
    """The log's five-second windows: time, frames, zone and samples."""
    zone, now, hz, out = 0, None, 100, []
    for line in lines:
        if line.startswith('[pc] '):
            m = HZ.match(line)
            if m:
                hz = int(m[1])
            elif now:
                now['pc'] += [(t, address(int(a, 16)), address(int(b, 16)))
                              for t, a, b in SAMPLE.findall(line)]
            continue
        m = ZONE.match(line)
        if m:
            zone = int(m[1])
            continue
        m = BEAT.match(line)
        if m:
            now = {'t': int(m[1]), 'frames': int(m[2]), 'zone': zone, 'pc': []}
            out.append(now)
    return [w for w in out if w['pc']], hz


def table(wins, hz, names):
    """Milliseconds a frame by function over some windows."""
    count = collections.Counter()
    for w in wins:
        count.update(names.of(pc) for _, pc, _ in w['pc'])
    frames = sum(w['frames'] for w in wins) or 1
    return {k: v * 1000 / hz / frames for k, v in count.items()}


def report(wins, hz, names, top):
    """The report's lines."""
    byfps = sorted(wins, key=lambda w: w['frames'])
    q = max(1, len(byfps) // 4)
    every, slow, fast = (table(s, hz, names)
                         for s in (wins, byfps[:q], byfps[-q:]))
    lines = [
        f'{len(wins)} windows; ms a frame: all {sum(every.values()):.1f}, '
        f'slowest quarter {sum(slow.values()):.1f}, '
        f'fastest {sum(fast.values()):.1f}',
        '    all    slow    fast  function'
    ]
    for name, ms in sorted(every.items(), key=lambda x: -x[1])[:top]:
        lines.append(f'{ms:7.2f} {slow.get(name, 0):7.2f} '
                     f'{fast.get(name, 0):7.2f}  {name}')
    return lines


def callers(wins, hz, names, want):
    """Who called one function, by the link register."""
    count = collections.Counter()
    for w in wins:
        count.update(
            names.of(lr) for _, pc, lr in w['pc'] if names.of(pc) == want)
    frames = sum(w['frames'] for w in wins) or 1
    return [f'{v * 1000 / hz / frames:7.2f}  {k}'
            for k, v in count.most_common(20)]


def main():
    """The command line."""
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('log')
    ap.add_argument('--elf', required=True)
    ap.add_argument('--zone', type=int)
    ap.add_argument('--from', dest='start', type=int, default=0)
    ap.add_argument('--to', type=int, default=1 << 30)
    ap.add_argument('--top', type=int, default=40)
    ap.add_argument('--callers', metavar='NAME')
    a = ap.parse_args()
    with open(a.log, encoding='utf-8', errors='replace') as f:
        wins, hz = windows(f)
    wins = [
        w for w in wins
        if a.start <= w['t'] <= a.to and (a.zone in (None, w['zone'])) and
        w['frames'] >= 5
    ]
    if not wins:
        sys.exit('no [pc] lines there: was FFXI_WII_PLAY_PROFILE set?')
    names = Names(a.elf)
    print('\n'.join(
        callers(wins, hz, names, a.callers) if a.callers else report(
            wins, hz, names, a.top)))


if __name__ == '__main__':
    main()
