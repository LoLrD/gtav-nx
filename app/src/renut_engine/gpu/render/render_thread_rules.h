/**
 * @file    gpu/render/render_thread_rules.h
 * @brief   Ports 570-572 (pgr4-nx's render-thread round, 2026-12-05; hardened): the rules of three of its items, pure.
 *          Checked by tools/tests/render_thread_rules_test.cpp. render/draw.cpp calls them.
 */
#pragma once

#include <cstdint>

namespace renut::gpu {

// Port 570 (renut_fetch_copy_contained): where a draw's fetch data [src, src + size) lies inside a copy queued this kick
// into the same upload chunk, [copy_src, copy_end) at copy_offset in it: the same end, a start at or after the copy's
// and a multiple of 16 bytes on (tools/deko3d_glsl_opt.py's aw4 pass needs every slot base a multiple of 16). Its offset
// in the chunk, or UINT32_MAX (not inside, or an offset past 4 GB). Every copy queued since the last kick reads guest
// memory at the kick, so a range inside a queued one holds the same bytes there.
inline uint32_t ContainedOffsetOf(uintptr_t copy_src, uintptr_t copy_end, uint32_t copy_offset, uintptr_t src,
                                  uint32_t size) {
  if (!src || !copy_src || copy_end != src + size || copy_src > src || ((src - copy_src) & 15u) != 0)
    return UINT32_MAX;
  const uintptr_t into = src - copy_src;
  if (into > uintptr_t(UINT32_MAX - copy_offset))
    return UINT32_MAX;
  return copy_offset + uint32_t(into);
}

// Port 571 (renut_push_constants_skip_compare): a dirty constant group the pushed buffer holds is pushed without the
// compare while under 1 in 10 of the groups compared turn out the same (counted over 1,024 compares); 1 group in 32 is
// still compared, to follow the rate. Pushing a group again is exact (the same bytes).
struct ConstCompareRate {
  uint32_t seen = 0, same = 0, tick = 0;
  bool skip = false;
};
// True: push the group without the compare (the tick advances only while skipping).
inline bool ConstCompareSkip(ConstCompareRate &r) {
  return r.skip && (++r.tick & 31u) != 0;
}
// A compare made: the rate follows it.
inline void ConstCompareNote(ConstCompareRate &r, bool same) {
  ++r.seen;
  r.same += same ? 1u : 0u;
  if (r.seen >= 1024u) {
    r.skip = r.same * 10u < r.seen;
    r.seen = r.same = 0;
  }
}

// Port 572 (renut_mesh_objects_2way): on a miss in a set of two mesh objects, which entry the new object goes over:
// the other entry (true) unless the first is free (empty or of an older generation), or when the other is free or was
// proven longer ago.
inline bool MeshFillOther(bool first_free, bool other_free, uint64_t first_proven, uint64_t other_proven) {
  return !first_free && (other_free || other_proven < first_proven);
}

}  // namespace renut::gpu
