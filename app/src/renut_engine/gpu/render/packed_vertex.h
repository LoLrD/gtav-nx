/**
 * @file    gpu/render/packed_vertex.h
 * @brief   The packed vertex formats (8_8_8_8, 2_10_10_10, 10_11_11, 11_11_10) to four floats a vertex.
 *
 * Each output float is a table's (vertex_format.cpp's ComponentTables), stored where it belongs at once. A decode into
 * an array that is copied out afterwards compiles to four stack slots, and every vertex then waits to read back eight
 * bytes that two separate stores have just written.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace renut::gpu::packed_vertex {

// Bits of each component from the low end of the swapped word; 0: the format has no such component.
struct Layout {
  uint32_t bits[4];

  constexpr uint32_t At(uint32_t component) const {
    uint32_t at = 0;
    for (uint32_t i = 0; i < component; ++i) at += bits[i];
    return at;
  }
};
inline constexpr Layout k8888{{8, 8, 8, 8}};
inline constexpr Layout k2101010{{10, 10, 10, 2}};
inline constexpr Layout k101111{{11, 11, 10, 0}};
inline constexpr Layout k111110{{10, 11, 11, 0}};

inline constexpr float kZero = 0.0f, kOne = 1.0f;

// Where one output float comes from: table[(word >> shift) & mask].
struct Lane {
  const float* table;
  uint32_t shift, mask;
};

[[gnu::always_inline]] inline void Store(uint8_t* dst, float x, float y, float z, float w) {
  std::memcpy(dst, &x, 4);
  std::memcpy(dst + 4, &y, 4);
  std::memcpy(dst + 8, &z, 4);
  std::memcpy(dst + 12, &w, 4);
}

// 'tables': a component's float by its raw value (null where the layout has none). 'swizzle': 0-3 a component, 4 and 5
// the constants 0 and 1, 6 and 7 read 0; a component the layout lacks is 0, or 1 for w. 'load' gives the word at a
// guest address, swapped.
template <Layout kLayout, typename LoadWord>
void Expand(const float* const tables[4], const uint8_t swizzle[4], const uint8_t* src, uint32_t src_stride,
            uint8_t* dst, uint32_t dst_stride, uint32_t count, LoadWord load) {
  static_assert(kLayout.bits[0] && kLayout.bits[1] && kLayout.bits[2]);
  constexpr uint32_t kY = kLayout.At(1), kZ = kLayout.At(2), kW = kLayout.At(3);
  constexpr uint32_t kXMask = (1u << kLayout.bits[0]) - 1u, kYMask = (1u << kLayout.bits[1]) - 1u;
  constexpr uint32_t kZMask = (1u << kLayout.bits[2]) - 1u;
  if (swizzle[0] == 0 && swizzle[1] == 1 && swizzle[2] == 2 &&
      (swizzle[3] == 3 || (!kLayout.bits[3] && swizzle[3] == 5))) {
    const float *const x = tables[0], *const y = tables[1], *const z = tables[2], *const w = tables[3];
    for (uint32_t v = 0; v < count; ++v, src += src_stride, dst += dst_stride) {
      const uint32_t word = load(src);
      float last = kOne;
      if constexpr (kLayout.bits[3] != 0) last = w[word >> kW];
      Store(dst, x[word & kXMask], y[(word >> kY) & kYMask], z[(word >> kZ) & kZMask], last);
    }
    return;
  }
  Lane lanes[4];
  for (uint32_t i = 0; i < 4; ++i) {
    const uint32_t from = swizzle[i];
    if (from < 4 && kLayout.bits[from])
      lanes[i] = {tables[from], kLayout.At(from), (1u << kLayout.bits[from]) - 1u};
    else
      lanes[i] = {from == 3 || from == 5 ? &kOne : &kZero, 0, 0};
  }
  const auto [x, y, z, w] = lanes;
  for (uint32_t v = 0; v < count; ++v, src += src_stride, dst += dst_stride) {
    const uint32_t word = load(src);
    Store(dst, x.table[(word >> x.shift) & x.mask], y.table[(word >> y.shift) & y.mask],
          z.table[(word >> z.shift) & z.mask], w.table[(word >> w.shift) & w.mask]);
  }
}

}  // namespace renut::gpu::packed_vertex
