#!/usr/bin/env python3
import argparse
import pathlib
import re
import tarfile

FRAME = re.compile(r'clip_(.+)\.(\d{4})\.(\d+)x(\d+)\.rgba')


def members(archive):
    whole = archive.stat().st_size
    try:
        with tarfile.open(archive, 'r:') as tar:
            while (member := tar.next()) and member.offset_data + member.size <= whole:
                yield member.name, (archive, member.offset_data, member.size)
    except tarfile.ReadError:
        return


class Captures:
    def __init__(self, folder):
        self.files = {}
        self.clips = {}
        loose = [p for p in folder.iterdir() if re.fullmatch(r'(clip|hud)_.+\.(rgba|bgra|txt)', p.name)]
        for path in sorted(loose, key=lambda p: p.stat().st_mtime):
            self.files[path.name] = (path, 0, path.stat().st_size)
            if path.name.startswith('clip_') and path.suffix == '.rgba' and path.with_suffix('.txt').exists():
                width, height = map(int, path.with_suffix('.txt').read_text().split()[:2])
                frame = width * height * 4
                self.clips[path.stem[len('clip_'):]] = (width, height, [(path, at, frame) for at in
                                                                       range(0, path.stat().st_size - frame + 1, frame)])
        for archive in sorted(folder.glob('captures_*.tar')):
            for name, place in members(archive):
                self.files[name] = place
                if m := FRAME.fullmatch(name):
                    if int(m[2]) == 0:
                        self.clips.pop(m[1], None)
                        self.clips[m[1]] = (int(m[3]), int(m[4]), [])
                    self.clips[m[1]][2].append(place)

    @staticmethod
    def bytes(place):
        path, at, size = place
        with open(path, 'rb') as file:
            file.seek(at)
            return file.read(size)

    def read(self, name):
        return self.bytes(self.files[name])

    def clip(self, name):
        width, height, places = self.clips[name]
        return width, height, bytearray().join(self.bytes(p) for p in places)


def main():
    ap = argparse.ArgumentParser(description='The pictures of a run: captures_*.tar and the loose files of older builds')
    ap.add_argument('folder', type=pathlib.Path)
    a = ap.parse_args()
    captures = Captures(a.folder)
    for name, (width, height, places) in captures.clips.items():
        print(f'clip {name}: {len(places)} frames {width}x{height}')
    takes = [n for n in captures.files if n.startswith('hud_') and not n.endswith('.txt')]
    if takes:
        print(f'interface takes: {len(takes)} pictures')


if __name__ == '__main__':
    main()
