"""Counts how much of the game's interface the replacement mods cover.

Reads the window index in docs/ui/windows.md and writes the totals to
docs/ui/progress.md. A window counts toward the total when the game can
open it: art layouts, layouts only in the DAT and windows with no code
reference are left out.

A window is done when a touch mod in host/mods covers it, and in
progress when the only files that cover it are not yet in git.

  python3 tools/ui_progress.py          rewrite docs/ui/progress.md
  python3 tools/ui_progress.py --check  print the totals only
"""
import argparse
import datetime
import os
import re
import subprocess
import textwrap

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
INDEX = os.path.join(ROOT, 'docs', 'ui', 'windows.md')
OUT = os.path.join(ROOT, 'docs', 'ui', 'progress.md')
UNUSED = ('No code reference', 'Dead code', 'No English layout')
ART_AREA = 'Art, fonts and frames'
BAR = 20


def read_index():
    """Returns [(area, name, what, source, touch files, sqwt files)]."""
    rows = []
    area = None
    with open(INDEX, encoding='utf-8') as f:
        for line in f:
            if line.startswith('## '):
                area = line[3:].strip()
                continue
            if not line.startswith('| `'):
                continue
            cells = [c.strip() for c in line.strip().strip('|').split('|')]
            name, what, source, touch, sqwt = cells
            rows.append((area, name.strip('`'), what, source,
                         re.findall(r'`([^`]+)`', touch),
                         re.findall(r'`([^`]+)`', sqwt)))
    return rows


def tracked_mods():
    """Returns the host/mods files git knows."""
    out = subprocess.run(['git', 'ls-files', 'host/mods'], cwd=ROOT,
                         capture_output=True, text=True, check=True)
    return {os.path.basename(p) for p in out.stdout.split()}


def needed(row):
    area, _, what, source, _, _ = row
    if area == ART_AREA or source == 'DAT':
        return False
    return not any(u in what for u in UNUSED)


def state(row, tracked):
    touch = row[4]
    if not touch:
        return 'open'
    if any(f in tracked for f in touch):
        return 'done'
    return 'in progress'


def bar(done, total):
    filled = round(BAR * done / total) if total else 0
    return '`' + '#' * filled + '.' * (BAR - filled) + '`'


def pct(done, total):
    return f'{round(100 * done / total)}%' if total else '-'


def tally(rows, tracked):
    """Returns ({area: [done, wip, total, sqwt]}, [open rows])."""
    areas = {}
    left = []
    for row in rows:
        if not needed(row):
            continue
        a = areas.setdefault(row[0], [0, 0, 0, 0])
        a[2] += 1
        if row[5]:
            a[3] += 1
        s = state(row, tracked)
        if s == 'done':
            a[0] += 1
            continue
        if s == 'in progress':
            a[1] += 1
        left.append((row, s))
    return areas, left


def write(areas, left):
    done = sum(a[0] for a in areas.values())
    wip = sum(a[1] for a in areas.values())
    total = sum(a[2] for a in areas.values())
    sqwt = sum(a[3] for a in areas.values())
    lines = [
        '# Replacement progress',
        '',
        'How many of the windows the game can open have a touch '
        'replacement. Made by `tools/ui_progress.py` from '
        '[windows.md](windows.md). Do not edit by hand.',
        '',
        f'**{done} of {total} windows done ({pct(done, total)})**, '
        f'{wip} in progress. Sqwt covers {sqwt}.',
        '',
        '- Done: a touch mod in git covers it.',
        '- In progress: only files not yet in git cover it.',
        '- Left out of the total: art, fonts, layouts the code never '
        'opens by name, and windows with no code reference.',
        '',
        f'Updated {datetime.date.today().isoformat()}.',
        '',
        '| Area | Done | Total | | Share | In progress | Sqwt |',
        '|---|---|---|---|---|---|---|',
    ]
    for area, (d, w, t, s) in areas.items():
        lines.append(f'| {area} | {d} | {t} | {bar(d, t)} | '
                     f'{pct(d, t)} | {w} | {s} |')
    lines += ['', '## Not done yet', '']
    by_area = {}
    for row, s in left:
        mark = ' (in progress)' if s == 'in progress' else ''
        by_area.setdefault(row[0], []).append(f'`{row[1]}`{mark}')
    for area, names in by_area.items():
        joined = ', '.join(names)
        lines.append(f'- **{area}**: {joined}')
    out = []
    for line in lines:
        if line.startswith(('|', '#')) or len(line) <= 76:
            out.append(line)
            continue
        indent = '  ' if line.startswith('- ') else ''
        out += textwrap.wrap(line, 76, subsequent_indent=indent,
                             break_on_hyphens=False)
    with open(OUT, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out) + '\n')
    return done, wip, total


def main():
    summary = __doc__.split('\n', maxsplit=1)[0]
    parser = argparse.ArgumentParser(description=summary)
    parser.add_argument('--check', action='store_true',
                        help='print the totals and write nothing')
    args = parser.parse_args()
    areas, left = tally(read_index(), tracked_mods())
    done = sum(a[0] for a in areas.values())
    wip = sum(a[1] for a in areas.values())
    total = sum(a[2] for a in areas.values())
    if not args.check:
        write(areas, left)
    print(f'{done} of {total} done ({pct(done, total)}), '
          f'{wip} in progress')


if __name__ == '__main__':
    main()
