// render/packed_vertex.h: every packed layout, swizzle and stride gives the floats a component by component decode
// gives, reads only the vertices' own words and writes only their own 16 bytes.
//   clang++ -std=c++20 -O2 -Iapp/src tools/tests/packed_vertex_test.cpp -o t && ./t
//   aarch64-linux-gnu-g++ -std=c++20 -O2 -static -Iapp/src tools/tests/packed_vertex_test.cpp -o t && qemu-aarch64 ./t
#include "renut_engine/gpu/render/packed_vertex.h"

#include <cstdio>
#include <memory>
#include <random>
#include <vector>

using namespace renut::gpu::packed_vertex;

static uint64_t g_vertices = 0, g_bad = 0;

static uint32_t Swapped(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

template <Layout kLayout>
static void Check(const std::vector<float> (&values)[4], const uint8_t swizzle[4], std::mt19937& random) {
  const uint32_t count = random() % 40;
  const uint32_t src_stride = random() % 8 == 0 ? 0 : 4 + random() % 45;
  const uint32_t dst_stride = 16 + 4 * (random() % 9);
  // The source on the heap at its exact size, for a sanitizer or valgrind to see a read past the last word.
  const size_t src_size = count ? size_t(count - 1) * src_stride + 4 : 0;
  const std::unique_ptr<uint8_t[]> src(new uint8_t[src_size]);
  for (size_t i = 0; i < src_size; ++i) src[i] = uint8_t(random());
  std::vector<uint8_t> got(size_t(count) * dst_stride + 64, 0xCD), want = got;

  const float* tables[4];
  for (uint32_t i = 0; i < 4; ++i) tables[i] = kLayout.bits[i] ? values[i].data() : nullptr;
  for (uint32_t v = 0; v < count; ++v) {
    const uint32_t word = Swapped(src.get() + size_t(v) * src_stride);
    float c[8] = {0, 0, 0, 1, 0, 1, 0, 0};
    for (uint32_t i = 0, at = 0; i < 4; at += kLayout.bits[i++])
      if (kLayout.bits[i]) c[i] = values[i][(word >> at) & ((1u << kLayout.bits[i]) - 1u)];
    for (uint32_t i = 0; i < 4; ++i) std::memcpy(&want[32 + size_t(v) * dst_stride + i * 4], &c[swizzle[i]], 4);
  }
  Expand<kLayout>(tables, swizzle, src.get(), src_stride, got.data() + 32, dst_stride, count, Swapped);
  g_vertices += count;
  if (got != want && ++g_bad <= 10)
    std::printf("differs: bits %u %u %u %u swizzle %u%u%u%u count %u strides %u %u\n", kLayout.bits[0], kLayout.bits[1],
                kLayout.bits[2], kLayout.bits[3], swizzle[0], swizzle[1], swizzle[2], swizzle[3], count, src_stride,
                dst_stride);
}

template <Layout kLayout>
static void Run(std::mt19937& random) {
  // A different bit pattern for every value of every component, so that a wrong table, shift or mask always shows.
  std::vector<float> values[4];
  for (uint32_t i = 0; i < 4; ++i)
    for (uint32_t raw = 0; kLayout.bits[i] && raw < (1u << kLayout.bits[i]); ++raw)
      values[i].push_back(float(int32_t(raw) - 700) + float(i + 1) * 4096.0f);
  for (uint32_t all = 0; all < 4096; ++all) {  // every swizzle: 8 selectors for each of the 4 outputs
    const uint8_t swizzle[4] = {uint8_t(all & 7), uint8_t((all >> 3) & 7), uint8_t((all >> 6) & 7), uint8_t(all >> 9)};
    Check<kLayout>(values, swizzle, random);
  }
  for (uint32_t round = 0; round < 4000; ++round) {  // the in-order loops
    const uint8_t swizzle[4] = {0, 1, 2, uint8_t(round & 1 ? 5 : 3)};
    Check<kLayout>(values, swizzle, random);
  }
}

int main() {
  std::mt19937 random(1);
  Run<k8888>(random);
  Run<k2101010>(random);
  Run<k101111>(random);
  Run<k111110>(random);
  std::printf("%llu vertices, %llu runs differ: %s\n", (unsigned long long)g_vertices, (unsigned long long)g_bad,
              g_bad ? "FAIL" : "PASS");
  return g_bad != 0;
}
