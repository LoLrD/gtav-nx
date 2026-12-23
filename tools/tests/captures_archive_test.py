#!/usr/bin/env python3
import hashlib
import os
import pathlib
import subprocess
import sys
import tarfile
import tempfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/mac'))
from captures import Captures  # noqa: E402

HARNESS = r'''
#include "renut_engine/gpu/backend/captures_archive.h"
#include <cstdio>
#include <string>
#include <thread>
#include <vector>
using namespace renut::gpu;
std::vector<uint8_t> Picture(unsigned seed, size_t size) {
  std::vector<uint8_t> data(size);
  for (size_t i = 0; i < size; ++i) data[i] = uint8_t((i * 2654435761u + seed * 40503u) >> 13);
  return data;
}
int main() {
  captures::Finish();
  std::thread other([] {
    for (unsigned k = 1; k <= 6; ++k) {
      captures::Put("hud_" + std::to_string(k) + "_before.bgra", Picture(100 + k, 64 * 36 * 4));
      captures::Put("hud_" + std::to_string(k) + "_size.txt", std::string("64 36 whole\n"));
    }
  });
  for (unsigned clip = 0; clip < 3; ++clip) {
    for (unsigned frame = 0; frame < 5; ++frame) {
      captures::WaitForRoom();
      char name[64];
      std::snprintf(name, sizeof(name), "clip_turn%u_on.%04u.33x17.rgba", clip, frame);
      captures::Put(name, Picture(clip * 10 + frame, 33 * 17 * 4));
    }
    captures::Put("clip_turn" + std::to_string(clip) + "_on.txt", std::string("33 17 30 5\n"));
  }
  other.join();
  captures::Finish();
  if (captures::Writing()) return 1;
  captures::Put("clip_late_off.0000.33x17.rgba", Picture(77, 33 * 17 * 4));
  captures::Finish();
  captures::Finish();
}
'''
STUBS = {
    'rex/filesystem.h': '#pragma once\n#include <cstdlib>\n#include <filesystem>\nnamespace rex::filesystem {\n'
                        'inline std::filesystem::path GetExecutableFolder() { return std::getenv("OUT"); }\n}\n',
    'rex/logging.h': '#pragma once\n#define REXLOG_INFO(...) (void)0\n#define REXLOG_WARN(...) (void)0\n',
}


def picture(seed, size):
    return bytes(((i * 2654435761 + seed * 40503 & 0xFFFFFFFF) >> 13) & 0xFF for i in range(size))


def build(folder, most):
    for name, text in STUBS.items():
        path = folder / 'stubs' / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
    source = (ROOT / 'app/src/renut_engine/gpu/backend/captures_archive.cpp').read_text()
    assert source.count('3ull << 30') == 1
    (folder / 'archive.cpp').write_text(source.replace('3ull << 30', most))
    (folder / 'main.cpp').write_text(HARNESS)
    subprocess.run(['clang++', '-std=c++20', '-O1', '-pthread', '-I', folder / 'stubs', '-I', ROOT / 'app/src', folder / 'archive.cpp',
                    folder / 'main.cpp', '-o', folder / 'run'], check=True)
    out = folder / 'out'
    out.mkdir()
    subprocess.run([folder / 'run'], env={**os.environ, 'OUT': str(out)}, check=True)
    return out / 'capturas'


def check(folder):
    captures = Captures(folder)
    assert sorted(captures.clips) == ['late_off', 'turn0_on', 'turn1_on', 'turn2_on'], captures.clips
    size = 33 * 17 * 4
    for clip in range(3):
        width, height, data = captures.clip(f'turn{clip}_on')
        assert (width, height) == (33, 17)
        assert data == b''.join(picture(clip * 10 + f, size) for f in range(5))
        assert captures.read(f'clip_turn{clip}_on.txt') == b'33 17 30 5\n'
    assert captures.clip('late_off')[2] == picture(77, size)
    for k in range(1, 7):
        assert captures.read(f'hud_{k}_before.bgra') == picture(100 + k, 64 * 36 * 4)
        assert captures.read(f'hud_{k}_size.txt') == b'64 36 whole\n'


def cut(folder, archive):
    data = archive.read_bytes()
    with tarfile.open(archive) as tar:
        places = [(m.name, m.offset_data, m.offset_data + m.size) for m in tar.getmembers()]
    short = folder / 'short'
    short.mkdir()
    for length in [0, 1, 511, 512, 513] + [e + d for _, s, e in places[:8] for d in (-1, 0, 1)] + [s for _, s, _ in places[:8]]:
        (short / archive.name).write_bytes(data[:length])
        got = Captures(short).files
        whole = [n for n, _, e in places if e <= length]
        assert list(got) == whole, (length, list(got), whole)


def old_files(folder):
    size = 33 * 17 * 4
    old = folder / 'old'
    old.mkdir()
    (old / 'clip_street_off1.rgba').write_bytes(picture(1, size) + picture(2, size))
    (old / 'clip_street_off1.txt').write_text('33 17 30 2\n')
    (old / 'hud_4_layer.rgba').write_bytes(picture(3, size))
    captures = Captures(old)
    assert captures.clip('street_off1') == (33, 17, bytearray(picture(1, size) + picture(2, size)))
    assert captures.read('hud_4_layer.rgba') == picture(3, size)


def main():
    with tempfile.TemporaryDirectory() as name:
        folder = pathlib.Path(name)
        one, parts = folder / 'one', folder / 'parts'
        one.mkdir()
        parts.mkdir()
        made = build(one, '3ull << 30')
        archives = sorted(made.glob('*'))
        assert len(archives) == 2, archives
        check(made)
        subprocess.run(['tar', '-tf', archives[0]], check=True, stdout=subprocess.DEVNULL)
        unpacked = folder / 'unpacked'
        unpacked.mkdir()
        subprocess.run(['tar', '-xf', archives[0], '-C', unpacked], check=True)
        assert hashlib.sha256((unpacked / 'hud_3_before.bgra').read_bytes()).digest() == hashlib.sha256(
            picture(103, 64 * 36 * 4)).digest()
        cut(folder, archives[0])
        split = build(parts, '20000')
        assert len(list(split.glob('*'))) > 4
        assert all(p.stat().st_size <= 20000 + 1024 for p in split.glob('*'))
        check(split)
        old_files(folder)
    print('captures_archive_test: OK')


if __name__ == '__main__':
    main()
