import argparse
import hashlib
import struct
from pathlib import Path

UPDATE_SIZE = 56389632
PATCH_SIZE = 8939520
XEX_SIZE = 26628096
UPDATE_SHA1 = '9f966d22140fec106bd2fcc64dd62969eebec7c8'
PATCH_SHA1 = 'ddd2f3eb6a3ec0611c6b0da9e3bdd9b5c40c87f6'
XEX_SHA1 = '264ff121bd285647e874118f21bb8666ec35d25b'
XEX_DELTA_PATCH_KEY = 0x5FF
INSTALLED = 'user/0000000000000000/545408A7/00000002'
PROGRAM = ['game/default.xex', 'game/default.xexp']
ARCHIVES = ['game/common.rpf', 'game/xbox360a.rpf', 'game/xbox360b.rpf', 'game/audio_rel.rpf',
            'game/sfx/audio_cs.rpf', 'game/sfx/audio_misc.rpf', 'game/sfx/audio_music.rpf',
            'game/sfx/audio_radio.rpf', 'update/update.rpf',
            *(f'{INSTALLED}/545408A70000000{i}/part{i}.rpf' for i in range(4))]
KNOWN_PROGRAM_FILES = [
    ('game/default.xex', XEX_SIZE, XEX_SHA1),
    ('game/default.xexp', PATCH_SIZE, PATCH_SHA1),
]


def _read_at(f, offset, length):
    f.seek(offset)
    data = f.read(length)
    if len(data) != length:
        raise ValueError('file is truncated')
    return data


def _xex_signature_sha1(path):
    with path.open('rb') as f:
        header = _read_at(f, 0, 0x18)
        if header[:4] != b'XEX2':
            raise ValueError('is not a valid XEX2 executable')
        sec_off = struct.unpack_from('>I', header, 0x10)[0]
        signature = _read_at(f, sec_off + 8, 0x100)
        return hashlib.sha1(signature).digest()


def _xexp_digest_source(path):
    with path.open('rb') as f:
        header = _read_at(f, 0, 0x18)
        if header[:4] != b'XEX2':
            raise ValueError('is not a valid XEX2 patch')
        opt_count = struct.unpack_from('>I', header, 0x14)[0]
        entries = _read_at(f, 0x18, opt_count * 8)
        for i in range(opt_count):
            key, val = struct.unpack_from('>II', entries, i * 8)
            if key == XEX_DELTA_PATCH_KEY:
                return _read_at(f, val + 12, 20)
        raise ValueError('has no delta patch descriptor (0x5FF)')


def _check_xex_pair(xex, xexp):
    if not xex.is_file() or not xexp.is_file():
        return None
    try:
        sig_sha1 = _xex_signature_sha1(xex)
    except ValueError as err:
        return f'game/default.xex {err}'
    try:
        digest_source = _xexp_digest_source(xexp)
    except ValueError as err:
        return f'game/default.xexp {err}'
    if sig_sha1 != digest_source:
        return ("game/default.xexp does not match game/default.xex: XEX patch signature hash doesn't match "
                '(wrong disc or TU27 patch)')
    return None


def warnings(data):
    xex = data / 'game/default.xex'
    xexp = data / 'game/default.xexp'
    if not xex.is_file() or not xexp.is_file() or _check_xex_pair(xex, xexp) is not None:
        return
    for name, expected_size, expected_sha1 in KNOWN_PROGRAM_FILES:
        file = data / name
        size = file.stat().st_size
        if size != expected_size:
            yield (f'{name} is {size} bytes (known revision is {expected_size}), '
                   'but the patch matches default.xex; this edition has not been tested')
            continue
        with file.open('rb') as f:
            if hashlib.file_digest(f, 'sha1').hexdigest() != expected_sha1:
                yield (f'{name} differs from the known Play disc / Title Update 27 revision, '
                       'but the patch matches default.xex; this edition has not been tested')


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
    pair_error = _check_xex_pair(data / 'game/default.xex', data / 'game/default.xexp')
    if pair_error:
        yield pair_error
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
    data = parser.parse_args().data
    found = list(problems(data))
    if found:
        raise SystemExit('The game folder is not complete (docs/building-gtav.md, "The game folder by hand"):\n  ' + '\n  '.join(found))
    for note in warnings(data):
        print(f'Warning: {note}')
    print('The game folder is complete.')


if __name__ == '__main__':
    main()
