import argparse
import hashlib
from pathlib import Path

UPDATE_SIZE = 56389632
PATCH_SIZE = 8939520
XEX_SIZE = 26628096
UPDATE_SHA1 = '9f966d22140fec106bd2fcc64dd62969eebec7c8'
PATCH_SHA1 = 'ddd2f3eb6a3ec0611c6b0da9e3bdd9b5c40c87f6'
XEX_SHA1 = '264ff121bd285647e874118f21bb8666ec35d25b'
INSTALLED = 'user/0000000000000000/545408A7/00000002'
PROGRAM = ['game/default.xex', 'game/default.xexp']
ARCHIVES = ['game/common.rpf', 'game/xbox360a.rpf', 'game/xbox360b.rpf', 'game/audio_rel.rpf',
            'game/sfx/audio_cs.rpf', 'game/sfx/audio_misc.rpf', 'game/sfx/audio_music.rpf',
            'game/sfx/audio_radio.rpf', 'update/update.rpf',
            *(f'{INSTALLED}/545408A70000000{i}/part{i}.rpf' for i in range(4))]
CHECKS = [
    ('game/default.xex', XEX_SIZE, XEX_SHA1, 'the expected Play Disc executable',
     'game/default.xex does not match the expected Play Disc revision (wrong region or modified)'),
    ('game/default.xexp', PATCH_SIZE, PATCH_SHA1, 'the one from Title Update 27',
     'game/default.xexp does not match Title Update 27 for this default.xex (wrong region/Media ID or modified)'),
    ('update/update.rpf', UPDATE_SIZE, UPDATE_SHA1, 'the one from Title Update 27',
     'update/update.rpf is changed or damaged: the game accepts only the one from Title Update 27, unchanged'),
]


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
    for name, expected_size, expected_sha1, size_label, sha1_error in CHECKS:
        file = data / name
        if not file.is_file():
            continue
        size = file.stat().st_size
        if size != expected_size:
            yield f'{name} is {size} bytes, {size_label} is {expected_size}'
            continue
        with file.open('rb') as f:
            if hashlib.file_digest(f, 'sha1').hexdigest() != expected_sha1:
                yield sha1_error


def main():
    parser = argparse.ArgumentParser(description='Check that a GTA V game folder is complete before a build.')
    parser.add_argument('data', type=Path, help='the folder with game/, update/ and user/')
    found = list(problems(parser.parse_args().data))
    if found:
        raise SystemExit('The game folder is not complete (docs/building-gtav.md, "The game folder by hand"):\n  ' + '\n  '.join(found))
    print('The game folder is complete.')


if __name__ == '__main__':
    main()
