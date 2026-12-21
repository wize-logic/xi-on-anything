#!/usr/bin/env python3
"""Updates the HorizonXI game on a Wii's SD card from a PC's HorizonXI.

  python3 tools/update_wii_game.py F:\\
  python3 tools/update_wii_game.py /mnt/f --check

Update the PC with the HorizonXI launcher first. It keeps each update's zip
in its Downloads folder. This script applies the zips the card lacks, in
order, the way the Wii launcher's "Check for updates" does
(platforms/wii/update): the zip's SquareEnix/FINAL FANTASY XI/ files go to
the card's game folder, the update's deleted files are removed, and
version.json says the new version. The rest of a zip (the PC launcher's
addons) is left out.

The card's game is <card>/xi/FINAL FANTASY XI unless --game says otherwise.
The zips are found through the HorizonXI launcher's settings
(HorizonXI-Launcher/storage.json), or given with --downloads.
"""
import argparse
import glob
import json
import os
import shutil
import sys
import urllib.request
import zipfile

API = 'https://api.horizonxi.com/api/v1/launcher/update-game?ver=0'
GAME_PREFIX = 'squareenix/final fantasy xi/'
USER_AGENT = 'xi-on-anything'


def say(text):
    print(text, flush=True)


def name_of(entry):
    """An update list entry as '2.1.2 (update 27)'."""
    marketing, number = entry['marketingVersion'], entry['version']
    return f'{marketing} (update {number})'


def version_key(text):
    """'2.0.10' -> (2, 0, 10), for comparing versions."""
    return tuple(int(p) if p.isdigit() else 0 for p in text.split('.'))


def read_installed(game):
    """(marketing version, update number, path) from the game folder or its
    parent, as the Wii reads it, or None."""
    for folder in (game, os.path.dirname(game.rstrip('/\\'))):
        path = os.path.join(folder, 'version.json')
        try:
            with open(path, encoding='utf-8') as f:
                data = json.load(f)
        except (OSError, ValueError):
            continue
        if isinstance(data, dict) and isinstance(data.get('version'), str):
            update = data.get('update')
            return (data['version'], update if isinstance(update, int) else 0,
                    path)
    return None


def installed_number(updates, marketing, number):
    """The update number installed: the file's own, else the newest entry
    with the same marketing version."""
    if number > 0:
        return number
    same = [
        e['version']
        for e in updates
        if version_key(e['marketingVersion']) == version_key(marketing)
    ]
    return max(same) if same else -1


def map_path(zpath):
    """A zip path to a path in the game folder: the relative path, '' for a
    file that is not the game's, or None for an unsafe path."""
    t = zpath.replace('\\', '/')
    if not t or t.startswith('/') or ':' in t:
        return None
    if any(part in ('.', '..') for part in t.split('/')):
        return None
    if len(t) <= len(GAME_PREFIX) or not t.lower().startswith(GAME_PREFIX):
        return ''
    return t[len(GAME_PREFIX):].lstrip('/')


def win_path(path):
    """A Windows path as this system sees it: itself on Windows, its /mnt
    form under WSL."""
    if os.name == 'nt' or len(path) < 3 or path[1] != ':':
        return path
    return '/mnt/' + path[0].lower() + path[2:].replace('\\', '/')


def launcher_storage():
    """The HorizonXI launcher's storage.json files on this computer."""
    found = []
    if os.environ.get('APPDATA'):
        found.append(
            os.path.join(os.environ['APPDATA'], 'HorizonXI-Launcher',
                         'storage.json'))
    found += glob.glob(
        os.path.expanduser('~/.config/HorizonXI-Launcher/storage.json'))
    found += glob.glob(
        '/mnt/c/Users/*/AppData/Roaming/HorizonXI-Launcher/storage.json')
    return [f for f in found if os.path.exists(f)]


def find_downloads():
    """The HorizonXI launcher's Downloads folder, from its settings."""
    for path in launcher_storage():
        try:
            with open(path, encoding='utf-8') as f:
                data = json.load(f)
            folder = win_path(data['paths']['downloadPath']['path'])
        except (OSError, ValueError, KeyError, TypeError):
            continue
        if os.path.isdir(folder):
            return folder
    return None


def extract(zip_path, game):
    """Writes the zip's game files into game. Each goes to a temporary name
    first, so a cut copy never leaves half a file. Reading checks each
    file's CRC."""
    written = left_out = 0
    with zipfile.ZipFile(zip_path) as z:
        for info in z.infolist():
            if info.is_dir():
                continue
            rel = map_path(info.filename)
            if rel is None:
                raise SystemExit(f'{zip_path}: unsafe path {info.filename}')
            if not rel:
                left_out += 1
                continue
            dest = os.path.join(game, *rel.split('/'))
            os.makedirs(os.path.dirname(dest), exist_ok=True)
            tmp = dest + '.xiu'
            with z.open(info) as src, open(tmp, 'wb') as out:
                shutil.copyfileobj(src, out, 1 << 20)
                out.flush()
                os.fsync(out.fileno())
            os.replace(tmp, dest)
            written += 1
    say(f'  {written} files written, {left_out} not the game\'s left out')


def delete(entry, game):
    for name in entry.get('deleteFiles') or []:
        rel = map_path(name)
        if not rel:
            continue
        dest = os.path.join(game, *rel.split('/'))
        if os.path.isdir(dest):
            shutil.rmtree(dest)
        elif os.path.exists(dest):
            os.remove(dest)
        else:
            continue
        say(f'  removed {rel}')


def write_version(game, entry):
    """version.json in the Wii updater's form."""
    path = os.path.join(game, 'version.json')
    tmp = path + '.xiu'
    with open(tmp, 'w', encoding='utf-8') as f:
        f.write(json.dumps({
            'version': entry['marketingVersion'],
            'update': entry['version']
        }) + '\n')
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, path)


def game_bytes(zip_path):
    with zipfile.ZipFile(zip_path) as z:
        return sum(i.file_size for i in z.infolist() if map_path(i.filename))


def main():
    ap = argparse.ArgumentParser(
        description='Update the HorizonXI game on a Wii SD card from the '
        'PC\'s HorizonXI downloads.')
    ap.add_argument('card', help='the SD card: F:\\ on Windows, /mnt/f or '
                    '/media/<you>/<card> on Linux')
    ap.add_argument('--game',
                    help='the game folder (default <card>/xi/FINAL FANTASY XI)')
    ap.add_argument('--downloads',
                    help='the HorizonXI launcher\'s Downloads folder '
                    '(default: from its settings)')
    ap.add_argument('--check',
                    action='store_true',
                    help='only say what would be applied')
    a = ap.parse_args()

    game = a.game or os.path.join(a.card, 'xi', 'FINAL FANTASY XI')
    if not os.path.isdir(game):
        raise SystemExit(f'no game folder at {game}')
    have = read_installed(game)
    if not have:
        raise SystemExit(f'no version.json in {game} or beside it: copy '
                         'the PC\'s Game/version.json there first')
    marketing, number, vpath = have
    downloads = a.downloads or find_downloads()
    if not downloads or not os.path.isdir(downloads):
        raise SystemExit('the HorizonXI launcher\'s Downloads folder was not '
                         'found: give it with --downloads')

    req = urllib.request.Request(API, headers={'User-Agent': USER_AGENT})
    with urllib.request.urlopen(req, timeout=30) as r:
        updates = sorted(json.load(r), key=lambda e: e['version'])
    installed = installed_number(updates, marketing, number)
    if installed < 0:
        raise SystemExit(f'version {marketing} ({vpath}) is not in '
                         'HorizonXI\'s update list')
    todo = [e for e in updates if e['version'] > installed]
    latest = updates[-1]
    say(f'card: {marketing} (update {installed}); latest '
        f'{name_of(latest)}; {len(todo)} to apply from {downloads}')
    if not todo:
        say('the card is up to date')
        return 0

    zips = []
    for e in todo:
        zip_name = e['updateZipName']
        path = os.path.join(downloads, zip_name)
        if not os.path.exists(path):
            raise SystemExit(f'{zip_name} is not in {downloads}: update the '
                             'PC with the HorizonXI launcher first')
        zips.append(path)
        say(f'  {name_of(e)}: {zip_name}')
    need = max(game_bytes(z) for z in zips)
    free = shutil.disk_usage(game).free
    if need + (64 << 20) > free:
        raise SystemExit(f'not enough room on the card: {need >> 20} MB '
                         f'needed, {free >> 20} MB free')
    if a.check:
        return 0

    for e, path in zip(todo, zips):
        say(f'{name_of(e)}:')
        extract(path, game)
        delete(e, game)
        write_version(game, e)
        say(f'  now at {name_of(e)}')
    say(f'done: the card has {name_of(todo[-1])}. Safely eject it before '
        'taking it out.')
    return 0


if __name__ == '__main__':
    sys.exit(main())
