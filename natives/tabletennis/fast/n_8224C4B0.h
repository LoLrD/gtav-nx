// sub_8224C4B0 - two animation frames joined: what one frame's DOFs do with those of the same key in the other.
//
//   r3 = frame A (written), r4 = frame B, f1 = a weight, r9 = what to do with a pair (A's DOF, B's DOF, the weight), r6 = a filter
//   that may leave a pair out or scale its weight (0: none), r5 and r7 = the filter's. Returns nothing. (The objects: anim_frame.h.)
//   The game's 34 places that call this know three filters. All look up the bone with the DOF's id in the skeleton at r7 -> +0:
//     sub_82248E58  +4 -> +16 a weight for each bone: the pair's weight is multiplied by its bone's, and a pair is left out if the bone's is
//                   not above 0, if there is no such bone, or if it is of no type but 0 and 1 (translation, rotation).
//     sub_82248F00  the same with a weight for each group of bones: +4 a group's number for each bone (negative: in none, left out), +12 a
//                   weight for each group.
//     sub_82248FB8  +8 the first and +12 the last bone wanted (negative: no bound); an id without a bone counts as the bone's number, and
//                   other types than 0 and 1 all pass. (+4 a table of weights, +20 a sorted list of bones: its one caller, sub_820DFB60,
//                   writes 0 to both.)
//
//     for each key both frames have:   sub_8224C848: A = B          sub_8224C858: A = A blended with B by the weight
//
// Blending: weights up to 0.001 leave A as it is, from 0.999 on A becomes B. Between, a translation is A + (B - A) * weight in all
// four words (VMX), a rotation the same after A was turned to B's side of the sphere (dot < 0: A negated), then made unit.
//
// Every pair of a match is a pair of the same two classes, 299 of 299 most of the time, and the game goes through two or three
// calls through pointers for each (the pair function, the class's method, "where is your value?") to move 16 bytes.
//
// Here:
//   - What is to be done is decided once, before the walk: nothing, copy or blend.
//   - A DOF's vtable and key are one eight-byte load; one comparison of two such words says "same key and same class".
//   - While the two lists run in step, a copy takes two pairs a round: list entries two to a load, one test for "the same keys, the
//     same class as the pair before" over all four DOFs, then two loads and two stores of values.
//   - A blend works in one register from end to end (the turn is a sign mask, not a branch).
//   - The store cards are marked once, for the block A's DOFs lie in.
//   - With a filter (a sixth of a match's calls; most weights are 0 or 1): the filter is part of the walk. The bones' table is walked
//     along with the list, both are sorted by id, and a pair of weight 1 is a copy like the others.
// Not here, and passed by none of the 34 places: any other filter or pair function, a range of bones with a table or a list, a
// weight that is no single-precision number. Then the copy runs.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// frames of 299 and 232 DOFs copied 14,512 and 11,285 cycles against 2,398 and 1,898 (17 %); blended with
// the filter sub_82248E58 20,918 against 5,508 (26 %). A frame of two DOFs is slower here, 269 against 220: what is decided
// before the walk.
#pragma once
#include "cpu/hot/natives/anim_frame.h"

namespace tt::native {

namespace join_8224C4B0 {
using namespace anim;

// d * (1 - w) + s * w on d's side, unit. The sums in the game's order, each step one rounding.
TT_INLINE f4 BlendQuat(f4 s, f4 d, float w) {
#if defined(__aarch64__)
  const float32x4_t vs = simde__m128_to_neon_f32(s), vd = simde__m128_to_neon_f32(d);
  float dot = vgetq_lane_f32(vs, 3) * vgetq_lane_f32(vd, 3);
  dot = vfmas_laneq_f32(dot, vgetq_lane_f32(vs, 0), vd, 0);
  dot = vfmas_laneq_f32(dot, vgetq_lane_f32(vs, 1), vd, 1);
  dot = vfmas_laneq_f32(dot, vgetq_lane_f32(vs, 2), vd, 2);
  const uint32x4_t turn = vshlq_n_u32(vdupq_n_u32(vcltzs_f32(dot)), 31);
  const float32x4_t from = vreinterpretq_f32_u32(veorq_u32(vreinterpretq_u32_f32(vd), turn));
  const float32x4_t r = vfmaq_n_f32(from, vsubq_f32(vs, from), w);
  float n = vgetq_lane_f32(r, 1) * vgetq_lane_f32(r, 1);
  n = vfmas_laneq_f32(n, vgetq_lane_f32(r, 0), r, 0);
  n = vfmas_laneq_f32(n, vgetq_lane_f32(r, 2), r, 2);
  n = vfmas_laneq_f32(n, vgetq_lane_f32(r, 3), r, 3);
  const float k = n == 0.0f ? 0.0f : 1.0f / __builtin_sqrtf(n);
  return simde__m128_from_neon_f32(vmulq_n_f32(r, k));
#else
  const float dot = fused(get<2>(d), get<2>(s), fused(get<1>(d), get<1>(s), fused(get<0>(s), get<0>(d), get<3>(s) * get<3>(d))));
  const f4 from = dot < 0.0f ? bxor(d, splat(-0.0f)) : d, by = sub(s, from);
  const f4 r = make(fused(get<0>(by), w, get<0>(from)), fused(get<1>(by), w, get<1>(from)), fused(get<2>(by), w, get<2>(from)),
                    fused(get<3>(by), w, get<3>(from)));
  const float n = fused(get<3>(r), get<3>(r), fused(get<2>(r), get<2>(r), fused(get<0>(r), get<0>(r), get<1>(r) * get<1>(r))));
  return mul(r, splat(n == 0.0f ? 0.0f : 1.0f / __builtin_sqrtf(n)));
#endif
}

TT_INLINE uint64_t raw64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}
// Two list entries: the first below, the second above.
TT_INLINE uint64_t Entries(const uint8_t* list) {
#if defined(__aarch64__)
  uint64_t v;
  __asm__("rev32 %0, %1" : "=r"(v) : "r"(raw64(list)));
  return v;
#else
  const uint64_t v = __builtin_bswap64(raw64(list));
  return v << 32 | v >> 32;
#endif
}

// Copies pairs of DOFs, two pairs a round, for as long as the keys on both sides are the same and all are of the class `kind`.
// `apart` gathers how far A's DOFs lie from list_a.
TT_INLINE void CopyRun(uint8_t* base, const uint8_t*& a, const uint8_t* a_end, const uint8_t*& b, const uint8_t* b_end, uint32_t kind,
                       uint32_t list_a, uint64_t& apart) {
  const uint32_t raw_kind = held(__builtin_bswap32(kind));
  const uint64_t start = uint64_t(list_a) << 32 | list_a;
  uint8_t* const values = held(base + 16);
  const size_t left = size_t(a_end - a) < size_t(b_end - b) ? size_t(a_end - a) : size_t(b_end - b);
  for (size_t rounds = left / 8; rounds != 0; --rounds) {
    const uint64_t to = Entries(a), from = Entries(b);
    const uint32_t to0 = uint32_t(to), to1 = uint32_t(to >> 32), from0 = uint32_t(from), from1 = uint32_t(from >> 32);
    const uint64_t a0 = raw64(at(base, to0)), a1 = raw64(at(base, to1));
    const uint64_t keys = (a0 ^ raw64(at(base, from0))) | (a1 ^ raw64(at(base, from1)));  // the flags (byte 4) may differ
    const uint32_t kinds = (uint32_t(a0) ^ raw_kind) | (uint32_t(a1) ^ raw_kind);
    if ((keys & 0xFFFFFF00FFFFFFFFull) != 0 || ((to | from) & 0x0000000F0000000Full) != 0 || kinds != 0) [[unlikely]] return;
    apart |= to - start;
    const f4 v0 = ldraw(at(values, from0));
    straw(at(values, to0), v0);
    straw(at(values, to1), ldraw(at(values, from1)));
    a += 8, b += 8;
  }
}

// Without a filter.
struct Every {};

// A skeleton's table of bones, walked along with the list: FindBone (anim_frame.h) for one walk, all of it in registers.
struct Table {
  const uint8_t* entries;
  uint32_t count, next = 0;  // the entry looked at first: the one behind the last found
  bool by_id;                // else an id is the bone's number

  Table(uint8_t* base, const uint8_t* skeleton) : entries(at(base, ld32(skeleton + 24))), count(ld16(skeleton + 28)), by_id((skeleton[23] & 2) != 0) {}
  explicit Table(std::nullptr_t) : entries(nullptr), count(0), by_id(false) {}

  TT_INLINE int32_t Find(uint32_t id) {
    if (!by_id) [[unlikely]] return int32_t(id);
    for (uint32_t i = next; i < count; ++i) {  // (278 of a frame's 299 are the next entry, 20 one to nine further on)
      const uint32_t entry = held(ld32(entries + 4 * size_t(i)));
      if (entry >> 16 < id) [[unlikely]] continue;
      if (entry >> 16 != id) [[unlikely]] break;
      next = i + 1;
      return int32_t(entry & 0xFFFFu);
    }
    Finder finder{next - 1};  // (the rotations begin at the table's start again; or there is no such bone)
    const int32_t bone = Search(entries, int32_t(count), id, finder);
    next = finder.last.load(std::memory_order_relaxed) + 1;
    return bone;
  }
};

// A single-precision number's bits: above 0, and no NaN. (The game compares in double, where the smallest numbers are above 0 too. The
// Switch's flush mode takes them for 0 in a comparison in single precision.)
TT_INLINE bool AboveZero(uint32_t bits) { return bits - 1 < 0x7F800000u; }

// sub_82248E58: a weight for each bone.
struct Weights {
  Table bones;
  const uint8_t* of_bone;

  // Does the pair whose DOFs have this head count, and with what of the weight w?
  TT_INLINE bool Takes(uint64_t head, float w, float& by) {
    if (((head >> 16) & 0xFFu) > 1) return false;
    const int32_t bone = bones.Find(uint32_t(head) & 0xFFFFu);
    if (bone < 0) return false;
    const uint32_t weight = ld32(of_bone + 4 * size_t(uint32_t(bone)));
    by = std::bit_cast<float>(weight) * w;
    return AboveZero(weight);
  }
};

// sub_82248F00: a weight for each group of bones.
struct Groups {
  Table bones;
  const uint8_t *of_bone, *of_group;

  TT_INLINE bool Takes(uint64_t head, float w, float& by) {
    if (((head >> 16) & 0xFFu) > 1) return false;
    const int32_t bone = bones.Find(uint32_t(head) & 0xFFFFu);
    if (bone < 0) return false;
    const int32_t group = int32_t(ld32(of_bone + 4 * size_t(uint32_t(bone))));
    if (group < 0) return false;
    const uint32_t weight = ld32(of_group + 4 * size_t(uint32_t(group)));
    by = std::bit_cast<float>(weight) * w;
    return AboveZero(weight);
  }
};

// sub_82248FB8: the bones from one to another.
struct Bones {
  Table bones;
  int32_t first, last;

  TT_INLINE bool Takes(uint64_t head, float w, float& by) {
    by = w;
    if (((head >> 16) & 0xFFu) > 1) return true;
    const uint32_t id = uint32_t(head) & 0xFFFFu;
    const int32_t found = bones.Find(id), bone = found < 0 ? int32_t(id) : found;
    return bone >= first && bone <= last;
  }
};

TT_INLINE void BlendPair(PPCContext& ctx, uint8_t* to, const uint8_t* from, bool turns, float w) {
  if (turns) {
    ctx.fpscr.disableFlushMode();
    st(to, BlendQuat(ld(from), ld(to), w));
  } else {
    ctx.fpscr.enableFlushMode();
    const f4 d = ld(to);
    st(to, madd(sub(ld(from), d), splat(w), d));
  }
}

template <bool kBlend, class Filter>
[[gnu::noinline]] void Join(PPCContext& ctx, uint8_t* base, const uint8_t* frame_a, const uint8_t* frame_b, float w, Filter filter) {
  constexpr bool kFiltered = !std::is_same_v<Filter, Every>;
  const uint32_t list_a = ld32(frame_a + 8), count_a = ld16(frame_a + 12), count_b = ld16(frame_b + 12);
  if (count_a == 0 || count_b == 0) [[unlikely]] return;
  const uint8_t* a = at(base, list_a);
  const uint8_t* const a_end = a + 4 * size_t(count_a);
  const uint8_t* b = at(base, ld32(frame_b + 8));
  const uint8_t* const b_end = b + 4 * size_t(count_b);
  const uint32_t rotation = held(kRotation), translation = held(kTranslation);

  uint32_t ea = ld32(a), eb = ld32(b);
  uint64_t reach = 0;
  bool wrote = !kFiltered;
  uint64_t head_a = ld64(at(base, ea)), head_b = ld64(at(base, eb));
  // false: that was the last one.
  const auto next_a = [&]() __attribute__((always_inline)) {
    if ((a += 4) == a_end) return false;
    ea = ld32(a), head_a = ld64(at(base, ea));
    return true;
  };
  const auto next_b = [&]() __attribute__((always_inline)) {
    if ((b += 4) == b_end) return false;
    eb = ld32(b), head_b = ld64(at(base, eb));
    return true;
  };
  for (;;) {
    const uint64_t apart = (head_a ^ head_b) & 0xFFFFFFFF00FFFFFFull;  // the flags are neither key nor class
    if ((apart & 0xFFFFFFu) != 0) {
      if (KeyOf(head_a) < KeyOf(head_b) ? !next_a() : !next_b()) break;
      continue;
    }
    const uint32_t kind = ClassOf(head_a);
    if constexpr (kFiltered) {
      float by;
      if (filter.Takes(head_a, w, by)) {
        if (apart != 0 || ((ea | eb) & 15) != 0 || (kind != rotation && kind != translation)) [[unlikely]] {
          CallVirtual(ctx, base, ea, kBlend ? kBlendFrom : kCopyFrom, eb, 0, by, 208);
        } else {
          uint8_t* const to = at(base, ea) + 16;
          const uint8_t* const from = at(base, eb) + 16;
          if (!kBlend || !(by < kNearOne)) {
            reach |= ea - list_a, wrote = true;
            straw(to, ldraw(from));
          } else if (by > kNearZero) {
            reach |= ea - list_a, wrote = true;
            BlendPair(ctx, to, from, kind == rotation, by);
          }
        }
      }
    } else if (apart != 0 || ((ea | eb) & 15) != 0 || (kind != rotation && kind != translation)) [[unlikely]] {
      CallVirtual(ctx, base, ea, kBlend ? kBlendFrom : kCopyFrom, eb, 0, w, 208);
    } else {
      uint8_t* const to = at(base, ea) + 16;
      const uint8_t* const from = at(base, eb) + 16;
      reach |= ea - list_a;
      if constexpr (!kBlend) {
        straw(to, ldraw(from));
        a += 4, b += 4;
        CopyRun(base, a, a_end, b, b_end, kind, list_a, reach);
        a -= 4, b -= 4;
      } else {
        BlendPair(ctx, to, from, kind == rotation, w);
      }
    }
    if (a + 4 == a_end || b + 4 == b_end) break;  // (neither list's next DOF is looked at when the other list is through)
    next_a(), next_b();
  }
  if (!wrote) return;
  // A's DOFs lie behind their list: no offset is greater than all of them or-ed together.
  const uint32_t length = uint32_t(reach) | uint32_t(reach >> 32);
  if (length < 0x100000u) [[likely]] {
    card(base, list_a, length + 32);
  } else {
    for (a = at(base, list_a); a != a_end; a += 4) card(base, ld32(a) + 16, 16);
  }
}

}  // namespace join_8224C4B0

inline bool n_8224C4B0(PPCContext& ctx, uint8_t* base) {
  using namespace join_8224C4B0;
  const bool blend = ctx.r9.u32 == 0x8224C858u;
  const float w = float(ctx.f1.f64);
  const uint32_t filter = ctx.r6.u32;
  if ((!blend && ctx.r9.u32 != 0x8224C848u) || (blend && double(w) != ctx.f1.f64)) [[unlikely]] return false;
  const uint8_t* const frame_a = at(base, ctx.r3.u32);
  const uint8_t* const frame_b = at(base, ctx.r4.u32);
  if (filter != 0) {
    const uint8_t* const data = at(base, ctx.r7.u32);
    const uint32_t skeleton = ld32(data), table = ld32(data + 4);
    const auto join = [&](const auto& of) __attribute__((always_inline)) {
      ctx.fpscr.disableFlushMode();
      if (blend) Join<true>(ctx, base, frame_a, frame_b, w, of);
      else Join<false>(ctx, base, frame_a, frame_b, w, of);
    };
    if (filter == 0x82248E58u) {
      join(Weights{Table(base, at(base, skeleton)), at(base, ld32(at(base, table) + 16))});
    } else if (filter == 0x82248F00u) {
      join(Groups{Table(base, at(base, skeleton)), at(base, table), at(base, ld32(data + 12))});
    } else {
      if (filter != 0x82248FB8u || table != 0 || ld32(data + 20) != 0) [[unlikely]] return false;
      const int32_t first = int32_t(ld32(data + 8)), last = int32_t(ld32(data + 12));
      join(Bones{skeleton != 0 ? Table(base, at(base, skeleton)) : Table(nullptr), first, last < 0 ? 0xFFFF : last});  // (a bone's number has 16 bits)
    }
  } else if (blend && w < kNearOne) {
    if (w > kNearZero) Join<true>(ctx, base, frame_a, frame_b, w, Every{});
  } else {
    Join<false>(ctx, base, frame_a, frame_b, w, Every{});
  }
  return true;
}

}  // namespace tt::native
