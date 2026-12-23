import argparse
import hashlib
from pathlib import Path

UPDATE_SIZE = 56389632
PATCH_SIZE = 8939520
UPDATE_SHA1 = '9f966d22140fec106bd2fcc64dd62969eebec7c8'
INSTALLED = 'user/0000000000000000/545408A7/00000002'
PROGRAM = ['game/default.xex', 'game/default.xexp']
ARCHIVES = ['game/common.rpf', 'game/xbox360a.rpf', 'game/xbox360b.rpf', 'game/audio_rel.rpf',
            'game/sfx/audio_cs.rpf', 'game/sfx/audio_misc.rpf', 'game/sfx/audio_music.rpf',
            'game/sfx/audio_radio.rpf', 'update/update.rpf',
            *(f'{INSTALLED}/545408A70000000{i}/part{i}.rpf' for i in range(4))]


def problems(data):
    for name in PROGRAM + ARCHIVES:
        file = data / name
        if not file.is_file():
            yield f'{name} is missing'
            continue
        with file.open('rb') as f:
            magic = f.read(4)
        if name in ARCHIVES and magic != b'RPF7':
            yield f'{name} is damaged: it is not a GTA V archive'
    patch = data / 'game/default.xexp'
    if patch.is_file() and patch.stat().st_size != PATCH_SIZE:
        yield f'game/default.xexp is {patch.stat().st_size} bytes, the one from Title Update 27 is {PATCH_SIZE}'
    update = data / 'update/update.rpf'
    if not update.is_file():
        return
    size = update.stat().st_size
    if size != UPDATE_SIZE:
        yield f'update/update.rpf is {size} bytes, the one from Title Update 27 is {UPDATE_SIZE}'
        return
    with update.open('rb') as f:
        if hashlib.file_digest(f, 'sha1').hexdigest() != UPDATE_SHA1:
            yield 'update/update.rpf is changed or damaged: the game accepts only the one from Title Update 27, unchanged'


def main():
    parser = argparse.ArgumentParser(description='Check that a GTA V game folder is complete before a build.')
    parser.add_argument('data', type=Path, help='the folder with game/, update/ and user/')
    found = list(problems(parser.parse_args().data))
    if found:
        raise SystemExit('The game folder is not complete (docs/building-gtav.md, "The game folder by hand"):\n  ' + '\n  '.join(found))
    print('The game folder is complete.')


if __name__ == '__main__':
    main()
