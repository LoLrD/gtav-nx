#!/usr/bin/env python3
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SOURCE = os.path.join(ROOT, 'app/src/renut_engine/gpu/backend/queued.cpp')

HARNESS = r'''
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <vector>
using u32 = uint32_t;
using i32 = int32_t;
struct ClearRect { i32 x1, y1, x2, y2; };
struct Desc { u32 word[6]; };
struct StackHeaderSet { u32 count = 0; u32 va[5] = {}; Desc desc[5] = {}; };
constexpr u32 kResolveTargetWords = 8;
struct DrawCapture {
  StackHeaderSet stack_headers;
  u32 flags = 0;
  bool has_rect = false, has_color = false, has_dest_format = false;
  ClearRect rect{};
  float color[4] = {};
  float depth = 0.0f;
  u32 stencil = 0;
  u32 dest_texture_va = 0;
  u32 resolve_targets[kResolveTargetWords] = {};
};
constexpr u32 kMostHeldClears = 16;
bool g_strip_joins = false, g_clear_joins = false;
struct Pool { void Give(DrawCapture *) {} } g_capture_pool;
struct Counter { uint64_t n = 0; void fetch_add(int, int) { ++n; } } g_resolve_clears_joined;
@PIECES@
struct HeldClears {
  u32 count = 0;
  DrawCapture *args[kMostHeldClears]{};
  EdramRange range[kMostHeldClears]{};
};
u32 JoinHeld(HeldClears &h) {
  const bool clear_joins_key = g_clear_joins;
@LOOP@
  return clears;
}

struct Target { u32 va, base, pitch, rows; bool depth; };
constexpr i32 kTileW = 4, kTileH = 4;
std::map<u32, Target> targets;
using Memory = std::vector<int>;

void Fill(Memory &edram, std::map<u32, Memory> &images, u32 va, const ClearRect &r, int value) {
  const Target &t = targets.at(va);
  Memory &image = images[va];
  image.resize(t.pitch * kTileW * t.rows * kTileH);
  for (i32 y = r.y1; y < std::min(r.y2, i32(t.rows) * kTileH); ++y)
    for (i32 x = r.x1; x < std::min(r.x2, i32(t.pitch) * kTileW); ++x) {
      const u32 tile = t.base + u32(y / kTileH) * t.pitch + u32(x / kTileW);
      edram[size_t(tile % 2048) * kTileW * kTileH + size_t(y % kTileH) * kTileW + size_t(x % kTileW)] = value;
      image[size_t(y) * t.pitch * kTileW + size_t(x)] = value;
    }
}

void Clear(Memory &edram, std::map<u32, Memory> &images, const DrawCapture &c) {
  const u32 source = c.flags & 7u;
  const int colour = c.has_color ? int(c.color[0] * 100) + 1 : 1;
  const int depth = int(c.depth * 100) + 1000 + int(c.stencil) * 7;
  if (c.flags & 0x100u) Fill(edram, images, c.resolve_targets[source < 4 ? source : 0], c.rect, colour);
  if (c.flags & 0x200u) Fill(edram, images, c.resolve_targets[4], c.rect, depth);
}

int main() {
  std::mt19937 rng(20261223);
  const auto pick = [&](u32 n) { return u32(rng() % n); };
  uint64_t batches = 0, joined = 0, edram_differs = 0, image_differs = 0, whole = 0, growth = 0;
  for (uint64_t round = 0; round < 400000; ++round) {
    targets.clear();
    const bool overlap = @OVERLAP@ && pick(2);
    const u32 pitch = 2 + pick(3), rows = 2 + pick(3);
    u32 base = pick(2) ? 0 : 2040;
    const u32 first = base;
    for (u32 k = 0; k < 5; ++k, base += pitch * rows) targets[100 + k] = {100 + k, base % 2048, pitch, rows, k == 4};
    const u32 other_pitch = 2 + pick(3);
    base = first + pick(pitch * rows * 3);
    for (u32 k = 0; k < 5; ++k, base += other_pitch * rows) targets[200 + k] = {200 + k, base % 2048, other_pitch, rows, k == 4};
    std::vector<DrawCapture> held(kMostHeldClears);
    HeldClears h;
    u32 bound[8] = {100, 101, 102, 103, 104, 0, 0, 0};
    const u32 want = 2 + pick(7);
    for (u32 n = 0; n < want; ++n) {
      if (overlap && !pick(3)) for (u32 k = 0, set = pick(2) ? 100 : 200; k < 5; ++k) bound[k] = set + k;
      DrawCapture c;
      c.has_rect = true;
      c.flags = pick(4) | (pick(5) ? 0x100u : pick(2) ? 0x300u : 0x200u);
      if (!pick(8)) c.flags = 4u | 0x200u | (pick(2) ? 0x100u : 0u);
      std::memcpy(c.resolve_targets, bound, sizeof(bound));
      const Target &t = targets.at(bound[(c.flags & 7u) == 4u ? 4 : c.flags & 7u]);
      const i32 w = i32(t.pitch) * kTileW, hgt = i32(t.rows) * kTileH;
      const i32 parts = 1 + i32(pick(3)), at = i32(pick(u32(parts)));
      if (pick(2)) c.rect = {0, hgt * at / parts, w, hgt * (at + 1) / parts};
      else c.rect = {w * at / parts, 0, w * (at + 1) / parts, hgt};
      c.has_color = pick(4) != 0;
      for (float &v : c.color) v = float(pick(2));
      if (pick(3)) c.color[0] = c.color[1] = c.color[2] = c.color[3] = 0;
      c.depth = float(pick(2));
      c.stencil = pick(2);
      c.stack_headers.count = pick(6) ? 0 : 1;
      c.stack_headers.va[0] = 7;
      c.stack_headers.va[3] = pick(2) ? pick(1000) : 0;
      if (h.count && pick(2)) {
        const DrawCapture &like = *h.args[pick(h.count)];
        const ClearRect at_first = like.rect;
        const u32 stale = c.stack_headers.va[3];
        const float unused = float(pick(2));
        c = like;
        c.stack_headers.va[3] = stale;
        if (!c.has_color) c.color[1] = unused;
        if (!(c.flags & 0x200u)) c.depth = unused;
        const i32 wide = at_first.x2 - at_first.x1, high = at_first.y2 - at_first.y1;
        const u32 side = pick(4);
        c.rect.x1 += side == 0 ? wide : side == 1 ? -wide : 0;
        c.rect.x2 += side == 0 ? wide : side == 1 ? -wide : 0;
        c.rect.y1 += side == 2 ? high : side == 3 ? -high : 0;
        c.rect.y2 += side == 2 ? high : side == 3 ? -high : 0;
      }
      const Target &source = targets.at(c.resolve_targets[(c.flags & 7u) == 4u ? 4 : c.flags & 7u]);
      if (c.rect.x1 < 0 || c.rect.y1 < 0 || c.rect.x2 > i32(source.pitch) * kTileW || c.rect.y2 > i32(source.rows) * kTileH) continue;
      EdramRange range;
      if ((c.flags & 7u) < 4 && !(c.flags & 0x200u)) range = {source.base, source.pitch * source.rows};
      bool passes = true;
      for (u32 i = 0; i < h.count; ++i)
        passes = passes && (RectsApart(c.rect, h.args[i]->rect) || (g_strip_joins && range.Apart(h.range[i])));
      if (!passes) break;
      held[h.count] = c;
      h.range[h.count] = g_strip_joins ? range : EdramRange{};
      h.args[h.count] = &held[h.count];
      ++h.count;
    }
    if (h.count < 2) continue;
    ++batches;
    Memory before(2048 * kTileW * kTileH), after = before;
    std::map<u32, Memory> images_before, images_after;
    for (u32 i = 0; i < h.count; ++i) Clear(before, images_before, *h.args[i]);
    const u32 count = h.count;
    const u32 left = JoinHeld(h);
    for (u32 i = 0; i < left; ++i) {
      Clear(after, images_after, *h.args[i]);
      const DrawCapture &c = *h.args[i];
      const Target &t = targets.at(c.resolve_targets[(c.flags & 7u) == 4u ? 4 : c.flags & 7u]);
      whole += left < count && c.rect.x1 == 0 && c.rect.y1 == 0 && c.rect.x2 == i32(t.pitch) * kTileW && c.rect.y2 == i32(t.rows) * kTileH;
    }
    joined += count - left;
    growth += count - left > 1;
    edram_differs += before != after;
    image_differs += images_before != images_after;
  }
  std::printf("%llu batches, %llu clears joined, %llu whole clears made, %llu batches of several joins: the images differ in %llu, "
              "the EDRAM in %llu\n", (unsigned long long)batches, (unsigned long long)joined, (unsigned long long)whole,
              (unsigned long long)growth, (unsigned long long)image_differs, (unsigned long long)edram_differs);
  return image_differs || edram_differs || !joined ? 1 : 0;
}
'''


def cut(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i) + len(end)]


def build(text, overlap, strips, folder):
    pieces = '\n'.join([
        cut(text, 'struct EdramRange {', '\n};\n'),
        cut(text, 'bool SameStackHeaders(', '\n}\n'),
        cut(text, 'bool RectsApart(const ClearRect &a, const ClearRect &b) {', '\n}\n'),
        cut(text, 'bool JoinClear(DrawCapture &held, const DrawCapture &next) {', '\n}\n'),
    ])
    loop = text[text.index('REXCVAR_GET(renut_resolve_clear_joins);\n') + len('REXCVAR_GET(renut_resolve_clear_joins);\n'):]
    loop = loop[:loop.index('  t_held_clears_push = true;')]
    loop = loop.replace('REXCVAR_GET(gtav_renut_strip_joins)', 'g_strip_joins').replace('std::memory_order_relaxed', '0')
    loop = loop.replace('banjo::renut_gpu::g_ab_off_plain', '0')
    code = HARNESS.replace('@PIECES@', pieces).replace('@LOOP@', loop).replace('@OVERLAP@', 'true' if overlap else 'false')
    code = code.replace('g_strip_joins = false, g_clear_joins = false',
                        'g_strip_joins = true, g_clear_joins = false' if strips else 'g_strip_joins = false, g_clear_joins = true')
    path = os.path.join(folder, 't.cpp')
    open(path, 'w').write(code)
    subprocess.run(['clang++', '-std=c++20', '-O2', path, '-o', os.path.join(folder, 't')], check=True)
    return subprocess.run([os.path.join(folder, 't')], capture_output=True, text=True)


def main():
    text = open(sys.argv[1] if len(sys.argv) > 1 else SOURCE, encoding='utf-8').read()
    failed = False
    with tempfile.TemporaryDirectory() as folder:
        for name, overlap, strips in (('strips, targets of their own EDRAM', False, True),
                                      ('strips, two sets of targets over each other', True, True),
                                      ('the base key alone', False, False)):
            run = build(text, overlap, strips, folder)
            failed = failed or run.returncode != 0
            print(f'{name}: {run.stdout.strip()}{run.stderr.strip()} -> {"ok" if not run.returncode else "FAIL"}')
    return failed


if __name__ == '__main__':
    sys.exit(main())
