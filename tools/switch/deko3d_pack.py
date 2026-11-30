"""All deko3d shader blobs of build/deko3d/dk and the .indirect markers of build/mac/spirv as one file with an index.

    python3 tools/switch/deko3d_pack.py [dk dir] [spirv dir] [out file]
"""
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DK = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, 'build', 'deko3d', 'dk')
SPIRV = sys.argv[2] if len(sys.argv) > 2 else os.path.join(ROOT, 'build', 'mac', 'spirv')
OUT = sys.argv[3] if len(sys.argv) > 3 else os.path.join(ROOT, 'build', 'deko3d', 'dk.pack')
NAME_BYTES = 44
ENTRY = struct.Struct(f'<{NAME_BYTES}sII')


def main():
    files = [(name, os.path.join(DK, name)) for name in sorted(os.listdir(DK)) if name.endswith('.spv')]
    markers = [name for name in sorted(os.listdir(SPIRV)) if name.endswith('.indirect')]
    names = [name for name, _ in files] + markers
    long_names = [name for name in names if len(name.encode()) >= NAME_BYTES]
    if long_names:
        sys.exit(f'names of {NAME_BYTES} bytes or more: {long_names[:3]}')
    offset = 8 + ENTRY.size * len(names)
    index = bytearray()
    blobs = []
    for name, path in files:
        data = open(path, 'rb').read()
        index += ENTRY.pack(name.encode(), offset, len(data))
        blobs.append(data)
        offset += len(data)
    for name in markers:
        index += ENTRY.pack(name.encode(), offset, 0)
    with open(OUT, 'wb') as out:
        out.write(b'GDKP' + struct.pack('<I', len(names)))
        out.write(index)
        for data in blobs:
            out.write(data)
    print(f'{OUT}: {len(files)} shaders, {len(markers)} markers, {offset >> 20} MB')


main()
