import argparse
import filecmp
import math
import os
import re
import shutil
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import check_game_data
import extract_iso
import stfs_extract

GB = 10 ** 9
IMAGE_GB = 6
BUILD_GB = 10
UNPACKED_GB = 16
CARD_GB = 17
MEMORY_GB = 7
TITLE_ID = 0x545408A7
PACKAGE = re.compile(r'(?:^|/)(545408A70000000[0-3])(?:/(part[0-3]\.(?:rpf|timestamp)))?$', re.I)
PLAY, INSTALL, UPDATE = 'the Play disc (disc 2)', 'the Install disc (disc 1)', 'Title Update 27'
HELP = 'What the folder must hold: docs/building-gtav.md, "Your game files".'


def files_in(folder):
    for path in sorted(folder.glob('*')) + sorted(folder.glob('*/*')):
        if path.is_file() and not path.name.startswith('.'):
            yield path


def disc_files(image):
    with image.open('rb') as f:
        try:
            base, _ = extract_iso.find_partition(f)
        except extract_iso.ExtractError:
            raise extract_iso.ExtractError('this is not a plain Xbox 360 disc image. A compressed one (CCI, GOD, ZAR) must be '
                                           'converted to .iso first') from None
        tree = extract_iso.walk(f, base, *extract_iso.read_volume_descriptor(f, base))
        files = {name.lower(): entry for name, entry in tree if not entry['is_dir'] and not name.startswith('$')}
    end = max((base + entry['sector'] * extract_iso.SECTOR + entry['size'] for entry in files.values()), default=0)
    if not files or end > image.stat().st_size:
        raise extract_iso.ExtractError('the disc image is damaged or was not copied whole')
    return base, files


def disc_kind(files):
    # Both retail discs have the three Play files. Only disc 1 has the install packages.
    if any(PACKAGE.search(name) for name in files):
        return INSTALL
    if {'default.xex', 'common.rpf', 'xbox360a.rpf'} <= files.keys():
        return PLAY
    return None


def update_files(package):
    # TU27 has a different default.xexp for each disc. Flat packages keep both files at the root.
    entries = package.entries()
    parent = next((e['index'] for e in entries
                   if e['dir'] and e['parent'] == -1 and e['name'].lower() == 'disc002'), -1)
    files = {e['name'].lower(): e for e in entries if not e['dir'] and e['parent'] == parent}
    for name, size in [('default.xexp', check_game_data.PATCH_SIZE), ('update.rpf', check_game_data.UPDATE_SIZE)]:
        if name not in files or files[name]['size'] != size:
            raise ValueError(f'missing or incorrect {name} for the Play disc in Title Update 27')
    return files


def sources(folder):
    found, notes = {}, []
    for path in files_in(folder):
        name = path.relative_to(folder)
        if path.suffix.lower() == '.iso':
            try:
                kind = disc_kind(disc_files(path)[1])
            except extract_iso.ExtractError as error:
                notes.append(f'{name}: {error}')
                continue
            if kind:
                found[kind] = path
            else:
                notes.append(f'{name}: this disc is not GTA V for the Xbox 360')
            continue
        with path.open('rb') as f:
            if f.read(4) not in (b'LIVE', b'PIRS', b'CON '):
                continue
        try:
            package = stfs_extract.Stfs(path)
            with package.f:
                if package.title_id != TITLE_ID:
                    raise ValueError('this package is not from GTA V')
                update_files(package)
        except ValueError as error:
            notes.append(f'{name}: {error}')
            continue
        found[UPDATE] = path
    return found, notes


def game_problems(folder):
    if (folder / 'game').is_dir():
        return list(check_game_data.problems(folder))
    if (folder / 'default.xex').is_file():
        return ['this looks like the "game" folder itself: give the folder above it, the one with game, update and user']
    found, notes = sources(folder)
    missing = [kind for kind in (INSTALL, PLAY, UPDATE) if kind not in found]
    if not missing:
        for kind, path in found.items():
            print(f'Found {kind}: {path.relative_to(folder)}')
        return []
    if not found and not notes:
        return ['there are no game files in it: neither the folders game, update and user nor disc images (.iso)']
    return notes + [f'{kind} is not in the folder' for kind in missing]


def used(folder):
    if not folder.is_dir():
        return 0
    return sum(f.lstat().st_blocks * 512 for f in folder.rglob('*') if not f.is_dir())


def room(needed, free):
    return f'{math.ceil(needed / GB)} GB needed, {free // GB} GB free'


def space_problems(unpacked, work, out):
    game = work / 'out/game'
    unpacked_size = used(game)
    docker = max(BUILD_GB * GB - (used(work) - unpacked_size), 0)
    if not unpacked:
        docker += max(UNPACKED_GB * GB - unpacked_size, 0)
    if os.environ['IMAGE_READY'] != '1':
        docker += IMAGE_GB * GB
    card = max(CARD_GB * GB - used(out / 'sd'), 0)
    docker_free = min(shutil.disk_usage(work).free, int(os.environ['DOCKER_FREE']))
    card_free = shutil.disk_usage(out).free
    if os.environ['SAME_DISK'] == '1':
        free = min(docker_free, card_free)
        if free < docker + card:
            yield f'not enough free disk space: {room(docker + card, free)}'
        return
    if docker_free < docker:
        yield f'not enough free space on the disk where Docker keeps its data: {room(docker, docker_free)}'
    if card_free < card:
        yield (f'not enough free space in the folder for the result: {room(card, card_free)}. To use another disk, write its '
               'folder after the game folder')


def memory_problems():
    total = os.sysconf('SC_PHYS_PAGES') * os.sysconf('SC_PAGE_SIZE')
    if total < MEMORY_GB * GB:
        yield (f'not enough memory for Docker: 8 GB needed, {total // GB} GB given. How to give it more: '
               'docs/building-gtav.md, "Problems"')


def check(folder, work, out):
    wrong = game_problems(folder)
    if wrong:
        raise SystemExit('Something is wrong with the folder of your game files:\n  ' + '\n  '.join(wrong) + '\n' + HELP)
    wrong = [*space_problems((folder / 'game').is_dir(), work, out), *memory_problems()]
    if wrong:
        raise SystemExit('The build cannot start:\n  ' + '\n  '.join(wrong))
    print('Your game files are complete, and there is room for the build.')


def save(target, size, write):
    # The discs' executables and their respective patches can have identical sizes.
    cached = target.is_file() and target.stat().st_size == size
    if cached and target.name not in ('default.xex', 'default.xexp'):
        return
    print(target, flush=True)
    target.parent.mkdir(parents=True, exist_ok=True)
    part = target.with_name(target.name + '.part')
    write(part)
    if cached and filecmp.cmp(part, target, shallow=False):
        part.unlink()
        return
    part.replace(target)


def save_disc_file(image, base, entry, target):
    with image.open('rb') as f:
        save(target, entry['size'], lambda part: extract_iso.extract_file(f, base, entry, str(part)))


def save_package_file(package, entry, target):
    save(target, entry['size'], lambda part: package.extract(entry, part))


def unpack(folder, target):
    found, _ = sources(folder)
    base, files = disc_files(found[PLAY])
    for name, entry in files.items():
        save_disc_file(found[PLAY], base, entry, Path(extract_iso._safe_destination(str(target / 'game'), name)))
    package = stfs_extract.Stfs(found[UPDATE])
    with package.f:
        update = update_files(package)
        save_package_file(package, update['default.xexp'], target / 'game/default.xexp')
        save_package_file(package, update['update.rpf'], target / 'update/update.rpf')
    installed = target / check_game_data.INSTALLED
    base, files = disc_files(found[INSTALL])
    for name, entry in files.items():
        match = PACKAGE.search(name)
        if not match:
            continue
        number = match[1].upper()
        if match[2]:
            save_disc_file(found[INSTALL], base, entry, installed / number / match[2])
            continue
        part = f'part{number[-1]}.rpf'
        if (installed / number / part).is_file():
            continue
        packed = target / number
        save_disc_file(found[INSTALL], base, entry, packed)
        package = stfs_extract.Stfs(packed)
        with package.f:
            for entry in package.entries():
                if entry['name'] == part:
                    save_package_file(package, entry, installed / number / part)
        packed.unlink()


def main():
    parser = argparse.ArgumentParser(description="Check the player's game files and unpack them from the discs.")
    commands = parser.add_subparsers(dest='command', required=True)
    checking = commands.add_parser('check')
    checking.add_argument('folder', type=Path)
    checking.add_argument('work', type=Path)
    checking.add_argument('out', type=Path)
    unpacking = commands.add_parser('unpack')
    unpacking.add_argument('folder', type=Path)
    unpacking.add_argument('target', type=Path)
    a = parser.parse_args()
    if a.command == 'check':
        check(a.folder, a.work, a.out)
        return
    try:
        unpack(a.folder, a.target)
    except (extract_iso.ExtractError, ValueError) as error:
        raise SystemExit(f'Could not unpack the game: {error}')


if __name__ == '__main__':
    main()
