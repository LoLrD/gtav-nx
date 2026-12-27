import argparse
import hashlib
import struct
from pathlib import Path

UPDATE_SIZE = 56389632
UPDATE_SHA1 = '9f966d22140fec106bd2fcc64dd62969eebec7c8'
TITLE_UPDATE = 27
DELTA_PATCH = 0x5FF
KNOWN_EDITION = bytes.fromhex('0cb59049b2d4bc0cb61ccfe0f1e3c44c78f851e3')
PROGRAM = {'game/default.xex': '264ff121bd285647e874118f21bb8666ec35d25b',
           'game/default.xexp': 'ddd2f3eb6a3ec0611c6b0da9e3bdd9b5c40c87f6'}
INSTALLED = 'user/0000000000000000/545408A7/00000002'
ARCHIVES = ['game/common.rpf', 'game/xbox360a.rpf', 'game/xbox360b.rpf', 'game/audio_rel.rpf',
            'game/sfx/audio_cs.rpf', 'game/sfx/audio_misc.rpf', 'game/sfx/audio_music.rpf',
            'game/sfx/audio_radio.rpf', 'update/update.rpf',
            *(f'{INSTALLED}/545408A70000000{i}/part{i}.rpf' for i in range(4))]


def sha1(file):
    with file.open('rb') as f:
        return hashlib.file_digest(f, 'sha1').hexdigest()


def xex_header(file):
    with file.open('rb') as f:
        start = f.read(0x18)
        if len(start) < 0x18 or start[:4] != b'XEX2':
            return None
        size = struct.unpack_from('>I', start, 8)[0]
        header = start + f.read(size - len(start))
    return header if len(header) == size else None


def signature_digest(xex):
    signature = struct.unpack_from('>I', xex, 0x10)[0] + 8
    return hashlib.sha1(xex[signature:signature + 0x100]).digest()


def delta_patch(patch):
    count = struct.unpack_from('>I', patch, 0x14)[0]
    return dict(struct.iter_unpack('>II', patch[0x18:0x18 + 8 * count])).get(DELTA_PATCH)


def program_problems(data):
    files = [data / name for name in PROGRAM]
    if not all(file.is_file() for file in files):
        return
    headers = [xex_header(file) for file in files]
    damaged = [name for name, header in zip(PROGRAM, headers) if header is None]
    if damaged:
        yield from (f'{name} is damaged: it is not an Xbox 360 program' for name in damaged)
        return
    xex, patch = headers
    delta = delta_patch(patch)
    if delta is None:
        yield 'game/default.xexp is not the patch of a title update'
        return
    target, _, digest = struct.unpack_from('>II20s', patch, delta + 4)
    if target >> 8 & 0xFFFF != TITLE_UPDATE:
        yield f'game/default.xexp is from another title update of GTA V, not number {TITLE_UPDATE}'
    elif digest != signature_digest(xex):
        yield ('game/default.xexp is not the patch for this default.xex. Title Update 27 has one for each disc: take default.xex '
               'from the Play disc (disc 2) and default.xexp from the folder disc002 of the update')
    elif digest == KNOWN_EDITION:
        yield from (f'{name} is changed or damaged' for name, known in PROGRAM.items() if sha1(data / name) != known)


def problems(data):
    for name in [*PROGRAM, *ARCHIVES]:
        file = data / name
        if not file.is_file():
            yield f'{name} is missing'
            continue
        with file.open('rb') as f:
            magic = f.read(4)
        if name in ARCHIVES and magic != b'RPF7':
            yield f'{name} is damaged: it is not a GTA V archive'
    yield from program_problems(data)
    update = data / 'update/update.rpf'
    if not update.is_file():
        return
    size = update.stat().st_size
    if size != UPDATE_SIZE:
        yield f'update/update.rpf is {size} bytes, the one from Title Update 27 is {UPDATE_SIZE}'
    elif sha1(update) != UPDATE_SHA1:
        yield 'update/update.rpf is changed or damaged: the game accepts only the one from Title Update 27, unchanged'


def warnings(data):
    if signature_digest(xex_header(data / 'game/default.xex')) != KNOWN_EDITION:
        yield 'this is another edition of the game than the one the port was made with, and nobody has built the port from it yet'


def main():
    parser = argparse.ArgumentParser(description='Check that a GTA V game folder is complete before a build.')
    parser.add_argument('data', type=Path, help='the folder with game/, update/ and user/')
    data = parser.parse_args().data
    found = list(problems(data))
    if found:
        raise SystemExit('The game folder is not complete (docs/building-gtav.md, "The game folder by hand"):\n  ' + '\n  '.join(found))
    for warning in warnings(data):
        print(f'Warning: {warning}')
    print('The game folder is complete.')


if __name__ == '__main__':
    main()
