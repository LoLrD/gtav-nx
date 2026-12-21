// gtav_changed_vectors.h: a store happens exactly when a byte differs, copies every byte, and touches nothing else.
//   clang++ -std=c++20 -O2 -Iapp/src/gtav tools/tests/gtav_changed_vectors_test.cpp -o t && ./t
//   aarch64-linux-gnu-g++ -std=c++20 -O2 -static -Iapp/src/gtav tools/tests/gtav_changed_vectors_test.cpp -o t && qemu-aarch64 ./t
#include "gtav_changed_vectors.h"

#include <cstdio>
#include <random>

static int g_bad = 0;

template <uint32_t Vectors>
static void Run(std::mt19937& random) {
  constexpr uint32_t kBytes = Vectors * 16;
  uint8_t to[kBytes + 32], from[kBytes + 32], before[kBytes + 32], want[kBytes + 32];
  for (uint32_t round = 0; round < 4000; ++round) {
    const uint32_t at = round & 15;
    for (uint32_t i = 0; i < sizeof(to); ++i) to[i] = uint8_t(random()), from[i] = to[i];
    // Equal, then a single bit at every position, then several.
    const bool each_bit = round >= 200 && round < 200 + kBytes * 8;
    const uint32_t flips = round < 200 ? 0 : each_bit ? 1 : random() % 5;
    for (uint32_t f = 0; f < flips; ++f) {
      const uint32_t bit = each_bit ? round - 200 : random() % (kBytes * 8);
      from[at + bit / 8] ^= uint8_t(1u << (bit % 8));
    }
    std::memcpy(before, to, sizeof(to));
    std::memcpy(want, to, sizeof(to));
    std::memcpy(want + at, from + at, kBytes);
    const bool differs = std::memcmp(before + at, from + at, kBytes) != 0;
    const bool stored = gtav::StoreVectorsIfChanged<Vectors>(to + at, from + at);
    if (stored != differs || std::memcmp(to, want, sizeof(to))) ++g_bad;
  }
}

int main() {
  std::mt19937 random(5);
  Run<1>(random);
  Run<4>(random);
  std::printf("%s: %d failures\n", g_bad ? "FAIL" : "PASS", g_bad);
  return g_bad != 0;
}
