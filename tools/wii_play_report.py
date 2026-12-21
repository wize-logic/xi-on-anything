#!/usr/bin/env python3
"""A short report of a play session on the Wii, read from its game log.

  python3 tools/wii_play_report.py               # the card at /mnt/f
  python3 tools/wii_play_report.py --card E:/    # another card path
  python3 tools/wii_play_report.py host64.log    # given logs

With no log named, it reads the card's host64.log and the earlier ones the
game keeps in logs/ (newest first). Each report lists the zones visited with
load time and frame rate, the stalls, the memory trouble and how the session
ended. Times are minutes:seconds into the session, to the 5 s beat.

The game logs what this reads when its card's meta.xml has
FFXI_WII_ZONE_TIME=1 (zones and frame rate) and FFXI_HEAP_LOG=zone (memory
at each zone-in). Without them the report says less. It prints counts and
zone numbers only: no addresses, names or passwords from the log.
"""
import argparse
import re
import sys
from pathlib import Path

CARD_DIR = 'apps/xi-on-anything'
STALL_FRAMES = 5  # a 5 s beat drawing fewer frames is a stall
LOW_FPS = 20.0

ZONE_NAMES = {
    100: 'West Ronfaure', 101: 'East Ronfaure', 106: 'North Gustaberg',
    107: 'South Gustaberg', 115: 'West Sarutabaruta',
    116: 'East Sarutabaruta', 230: "Southern San d'Oria",
    231: "Northern San d'Oria", 232: "Port San d'Oria",
    234: 'Bastok Mines', 235: 'Bastok Markets', 236: 'Port Bastok',
    237: 'Metalworks', 238: 'Windurst Waters', 239: 'Windurst Walls',
    240: 'Port Windurst', 241: 'Windurst Woods', 243: "Ru'Lude Gardens",
    244: 'Upper Jeuno', 245: 'Lower Jeuno', 246: 'Port Jeuno',
}

BEAT = re.compile(r'^\[beat\] (\d+)s: (\d+) frames \(\+(\d+)\)')
SWAP_SLOW = re.compile(r'; swap: [^;]*?slow (\d+) ms')
ZONE_OUT = re.compile(r'^\[zone-out\] zone=(-?\d+) receipt_ms=(\d+)')
ZONE_IN = re.compile(
    r'^\[zone-time\] visit=(\d+) zone=(-?\d+) receipt_ms=(\d+)')
TERRAIN = re.compile(
    r'^\[zone-time\] visit=(\d+) zone=(-?\d+) frame=\d+ '
    r'first_(?:zonegx|map)_ms=(\d+)')
TIMEOUT = re.compile(r'^\[zone-time\] visit=(\d+) zone=(-?\d+) timeout')
FPS = re.compile(
    r'^\[zone-fps\] visit=(\d+) zone=(-?\d+) frames=(\d+) us=(\d+) '
    r'max_us=(\d+) over50ms=(\d+)')
FIRST_ZONE = re.compile(r'^\[recomp\] zone-in: zone (\d+)')
HEAP = re.compile(r'^\[heap\] (zone-in|full): data ([\d.]+) used ([\d.]+) free '
                  r'([\d.]+) largest')
HEAP_ERROR = re.compile(r"^\[ps2\] the game's error (0x[0-9a-f]+)")
EVICT_NONE = re.compile(r'^\[ps2\] the cache found nothing to free \((\d+)')
SPILL = re.compile(r'^\[ps2\] the Data heap had no room for ([\d.]+) MB: '
                   r'(taken from the Elem heap|the Elem heap had none)')
EXIT = re.compile(r'^done: exit (-?\d+)')


def zone_name(zone):
    """The zone's number, with its name when known."""
    name = ZONE_NAMES.get(zone)
    return f'{zone} ({name})' if name else str(zone)


def clock(seconds):
    """Seconds as m:ss."""
    return f'{int(seconds) // 60}:{int(seconds) % 60:02d}'


class Session:
    """What one game log says about a play session."""

    def __init__(self):
        self.seconds = 0
        self.frames = 0
        self.visits = []
        self.stalls = []  # (time, frames, swap ms)
        self.heap_errors = {}
        self.evict_none = 0
        self.evict_none_at = None
        self.spills = []  # (time, MB, taken)
        self.heap_full = None
        self.first_zone = None
        self.ending = None
        self.last_lines = []
        self._out = None  # the last zone-out: (zone, receipt ms)

    def _visit(self, number):
        for visit in reversed(self.visits):
            if visit['visit'] == number:
                return visit
        return None

    def read(self, lines):
        """Reads the log's lines in order."""
        for line in lines:
            line = line.rstrip('\n')
            self._line(line)
            if line and not EVICT_NONE.match(line):
                self.last_lines = (self.last_lines + [line])[-3:]
        return self

    def _line(self, line):
        if m := BEAT.match(line):
            self.seconds, self.frames = int(m[1]), int(m[2])
            added = int(m[3])
            if added < STALL_FRAMES and self.frames:
                slow = SWAP_SLOW.search(line)
                self.stalls.append(
                    (self.seconds, added, int(slow[1]) if slow else 0))
        elif m := ZONE_OUT.match(line):
            self._out = (int(m[1]), int(m[2]))
        elif m := ZONE_IN.match(line):
            out = self._out
            self.visits.append(
                dict(visit=int(m[1]), zone=int(m[2]), at=self.seconds,
                     receipt=int(m[3]),
                     out_ms=out[1] if out else None, load_ms=None,
                     frames=0, us=0, low=None, worst_us=0, over50=0,
                     timeout=False, heap=None))
            self._out = None
        elif m := TERRAIN.match(line):
            visit = self._visit(int(m[1]))
            if visit:
                start = visit['out_ms'] or visit['receipt']
                visit['load_ms'] = visit['receipt'] - start + int(m[3])
        elif m := TIMEOUT.match(line):
            visit = self._visit(int(m[1]))
            if visit:
                visit['timeout'] = True
        elif m := FPS.match(line):
            self._fps(m)
        elif m := HEAP.match(line):
            used, free, largest = float(m[2]), float(m[3]), float(m[4])
            if m[1] == 'full':
                self.heap_full = self.heap_full or (self.seconds, used, free)
            elif self.visits:
                self.visits[-1]['heap'] = (used, free, largest)
        elif m := HEAP_ERROR.match(line):
            self.heap_errors[m[1]] = self.heap_errors.get(m[1], 0) + 1
        elif m := EVICT_NONE.match(line):
            self.evict_none = int(m[1])
            self.evict_none_at = self.evict_none_at or self.seconds
        elif m := SPILL.match(line):
            self.spills.append((self.seconds, float(m[1]),
                                m[2].startswith('taken')))
        elif m := FIRST_ZONE.match(line):
            self.first_zone = self.first_zone or int(m[1])
        elif m := EXIT.match(line):
            self.ending = f'the game exited (code {m[1]})'

    def _fps(self, m):
        visit = self._visit(int(m[1]))
        if not visit:
            return
        frames, us = int(m[3]), int(m[4])
        visit['frames'] += frames
        visit['us'] += us
        visit['worst_us'] = max(visit['worst_us'], int(m[5]))
        visit['over50'] += int(m[6])
        if us:
            fps = frames * 1e6 / us
            visit['low'] = fps if visit['low'] is None else min(
                visit['low'], fps)


def _zone_lines(session):
    out = ['Zones', '  zone                      arrived  load    FPS  '
           'lowest  worst frame  data heap free']
    for v in session.visits:
        load = f"{v['load_ms'] / 1000:.1f} s" if v['load_ms'] else (
            'never' if v['timeout'] else '-')
        fps = f"{v['frames'] * 1e6 / v['us']:.1f}" if v['us'] else '-'
        low = f"{v['low']:.1f}" if v['low'] is not None else '-'
        worst = f"{v['worst_us'] / 1000:.0f} ms" if v['worst_us'] else '-'
        heap = f"{v['heap'][1]:.1f} MB" if v['heap'] else '-'
        out.append(f"  {zone_name(v['zone']):<26}{clock(v['at']):>7}  "
                   f'{load:<7}{fps:>5}  {low:>6}  {worst:>11}  {heap:>14}')
    return out


def _problem_lines(session):
    out = []
    low = [v for v in session.visits if v['low'] is not None and
           v['low'] < LOW_FPS]
    for v in low:
        out.append(f"- {zone_name(v['zone'])}: frame rate fell to "
                   f"{v['low']:.1f} FPS; {v['over50']} frames over 50 ms.")
    for v in session.visits:
        if v['timeout'] or (v is session.visits[-1] and not v['load_ms']
                            and session.evict_none):
            out.append(f"- {zone_name(v['zone'])} never finished loading.")
    if session.stalls:
        worst = sorted(session.stalls, key=lambda s: s[1])[:5]
        at = ', '.join(f'{clock(t)} ({f} frames, swap {ms / 1000:.1f} s)'
                       for t, f, ms in sorted(worst)).replace(
                           '(1 frames', '(1 frame')
        out.append(f'- {len(session.stalls)} stalls of 5 s with under '
                   f'{STALL_FRAMES} frames. Worst: {at}.')
    if session.heap_full:
        t, used, free = session.heap_full
        out.append(f'- The Data heap filled at {clock(t)}: {used:.2f} MB '
                   f'used, {free:.2f} MB free.')
    for code, n in sorted(session.heap_errors.items()):
        what = ' (a heap full)' if code == '0x7d2' else ''
        # The game logs its first 20 errors only.
        times = f'{n} or more' if n >= 20 else str(n)
        out.append(f"- The game's error {code}{what}: {times} times.")
    taken = [s for s in session.spills if s[2]]
    if taken:
        biggest = max(s[1] for s in taken)
        out.append(f'- {len(taken)} Data blocks went to the Elem heap '
                   f'(largest {biggest:.2f} MB).')
    if len(taken) < len(session.spills):
        out.append(f'- {len(session.spills) - len(taken)} Data blocks found '
                   f'no room in the Elem heap either.')
    if session.evict_none:
        out.append(f'- From {clock(session.evict_none_at)} the cache found '
                   f'nothing to free {session.evict_none:,} times: the game '
                   f'was stuck waiting for memory.')
    return out or ['- None found.']


def report(name, session):
    """The report's lines for one log."""
    fps = session.frames / session.seconds if session.seconds else 0.0
    out = [f'{name}: {clock(session.seconds)} played, '
           f'{session.frames:,} frames, {fps:.1f} FPS on average']
    if session.visits:
        out += [''] + _zone_lines(session)
    elif session.first_zone is not None:
        out += ['', f'Zone: {zone_name(session.first_zone)} (turn on '
                f'FFXI_WII_ZONE_TIME=1 for times and frame rate)']
    out += ['', 'Problems'] + _problem_lines(session)
    ending = session.ending
    if not ending:
        ending = ('the log stops: the game hung or the Wii was turned off'
                  if not session.evict_none else
                  'the log stops while the game waits for memory')
    out += ['', f'End: {ending}.']
    if not session.ending and session.last_lines:
        out += ['Last lines:'] + [f'  {line[:150]}'
                                  for line in session.last_lines]
    return out


def card_logs(card):
    """The card's game logs, newest first."""
    base = Path(card) / CARD_DIR
    logs = [base / 'host64.log']
    logs += sorted((base / 'logs').glob('host64.*.log'),
                   key=lambda p: int(p.name.split('.')[1]))
    return [p for p in logs if p.is_file()]


def main():
    ap = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument('logs', nargs='*', type=Path)
    ap.add_argument('--card', default='/mnt/f',
                    help='the SD card when no log is named (default /mnt/f)')
    ap.add_argument('--all', action='store_true',
                    help="also the card's earlier logs, not just the newest")
    args = ap.parse_args()
    logs = args.logs or card_logs(args.card)
    if not args.logs and not args.all:
        logs = logs[:1]
    if not logs:
        sys.exit(f'no game log found on {args.card}')
    for i, log in enumerate(logs):
        with log.open(encoding='utf-8', errors='replace') as stream:
            session = Session().read(stream)
        if i:
            print()
        print('\n'.join(report(str(log), session)))


if __name__ == '__main__':
    main()
