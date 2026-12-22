import argparse
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import stfs_extract
from extract_iso import SECTOR, XDVDFS_MAGIC

PARTITION = 0x0FD90000
FIRST_FREE_SECTOR = 40
DIRECTORY = 0x10
TITLE_ID = 0x545408A7
TITLE_UPDATE = 0xB0000


def tree(folder):
    return {p.name: tree(p) if p.is_dir() else p for p in sorted(folder.iterdir()) if p.name != '.DS_Store'}


class Disc:
    def __init__(self):
        self.next = FIRST_FREE_SECTOR
        self.blobs = []

    def place(self, size):
        sector = self.next
        self.next += max(1, (size + SECTOR - 1) // SECTOR)
        return sector

    def directory(self, items):
        steps = [(14 + len(name) + 3) // 4 * 4 for name in items]
        table = bytearray(b'\xff' * sum(steps))
        sector = self.place(len(table))
        at = 0
        for i, (name, item) in enumerate(items.items()):
            if isinstance(item, dict):
                (start, size), attributes = self.directory(item), DIRECTORY
            else:
                size, attributes = item.stat().st_size, 0
                start = self.place(size)
                self.blobs.append((start, item))
            right = (at + steps[i]) // 4 if i + 1 < len(steps) else 0
            struct.pack_into('<HHIIBB', table, at, 0, right, start, size, attributes, len(name))
            table[at + 14:at + 14 + len(name)] = name.encode('latin-1')
            at += steps[i]
        self.blobs.append((sector, bytes(table)))
        return sector, len(table)

    def write(self, path, items):
        root = self.directory(items)
        volume = bytearray(SECTOR)
        volume[:20] = volume[0x7EC:0x800] = XDVDFS_MAGIC
        struct.pack_into('<II', volume, 0x14, *root)
        with path.open('wb') as out:
            out.seek(PARTITION + 32 * SECTOR)
            out.write(volume)
            for sector, blob in self.blobs:
                out.seek(PARTITION + sector * SECTOR)
                if isinstance(blob, bytes):
                    out.write(blob)
                    continue
                with blob.open('rb') as source:
                    while data := source.read(1 << 24):
                        out.write(data)
            out.truncate(PARTITION + self.next * SECTOR)


def write_package(path, files):
    package = stfs_extract.Stfs.__new__(stfs_extract.Stfs)
    package.tables_per_level = 1
    package.data_base = 0xB000
    header = bytearray(package.data_base)
    header[:4] = b'LIVE'
    struct.pack_into('>II', header, 0x340, 0xAD0E, TITLE_UPDATE)
    struct.pack_into('>I', header, 0x360, TITLE_ID)
    header[0x37B] = 1
    struct.pack_into('<H', header, 0x37C, 1)
    names = bytearray(stfs_extract.BLOCK)
    block = 1
    with path.open('wb') as out:
        out.write(header)
        for i, source in enumerate(files):
            data = source.read_bytes()
            count = (len(data) + stfs_extract.BLOCK - 1) // stfs_extract.BLOCK
            at = i * 0x40
            names[at:at + len(source.name)] = source.name.encode()
            names[at + 0x28] = 0x40 | len(source.name)
            names[at + 0x29:at + 0x2C] = count.to_bytes(3, 'little')
            names[at + 0x2F:at + 0x32] = block.to_bytes(3, 'little')
            struct.pack_into('>hI', names, at + 0x32, -1, len(data))
            for j in range(count):
                out.seek(package.offset(block + j))
                out.write(data[j * stfs_extract.BLOCK:(j + 1) * stfs_extract.BLOCK])
            block += count
        out.seek(package.offset(0))
        out.write(names)


def main():
    parser = argparse.ArgumentParser(description='Make disc images and an update package from an unpacked game, to test '
                                                 'the build that starts from discs.')
    parser.add_argument('data', type=Path, help='the folder with game/, update/ and user/')
    parser.add_argument('out', type=Path)
    a = parser.parse_args()
    a.out.mkdir(parents=True, exist_ok=True)
    play = tree(a.data / 'game')
    del play['default.xexp']
    Disc().write(a.out / 'GTA V (Disc 2).iso', play)
    Disc().write(a.out / 'GTA V (Disc 1).iso', {'content': tree(a.data / 'user')})
    write_package(a.out / 'tu00000009_00000000', [a.data / 'game/default.xexp', a.data / 'update/update.rpf'])


if __name__ == '__main__':
    main()
