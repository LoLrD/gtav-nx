// The animation frame code's shared parts (n_82249590, n_8224CDE8, n_8224C4B0, n_8224C868, n_822484B8): the guest's objects, the
// classes behind their virtual calls, and the two things all of it does again and again: read a curve at a time, find a
// bone by its id.
//
//   Frame      +8 list of DOF pointers, +12 (u16) their number. The DOFs lie in one block behind the list, 32 bytes each, in no
//              order; the list is sorted by key.
//   DOF        +0 vtable, +4 flags, +5 type (0 translation, 1 rotation), +6 (u16) bone id, +16 the value (xyz, or a quaternion
//              xyzw). Key = type << 16 | id: the word at +4 without its flags.
//   Clip       +10 (u16) frames, +12 length in seconds, +36 list of track pointers sorted by the same key, +40 (u16) their number.
//   Track      +0 type, +1 what its curves are (high four bits: 0 one curve of the whole value, 1 one curve a component,
//              2 x, y and z of a unit quaternion), +2 (u16) bone id, +4 list of curve pointers.
//   Curve      +0 vtable, then by class:  constant: +8 the value;  constant quaternion: +16 the value;
//              floats: +8 samples, +12 (u16) their number;  packed: the same with 16-bit samples s, +16 scale, +20 bias:
//              s * scale / 65500 + bias.
//   Pose       +4 skeleton, +12 bone matrices (80 bytes: three rows of four words, the translation at +48, flags at +72).
//   Skeleton   +20 flags (bit 1: bones are found by id), +24 table of (u16 id, u16 bone) sorted by id, +28 (u16) its length.
//
// A class is known by its vtable's address (the vtables are constants of the image). Anything else is called for real.
#pragma once
#include <atomic>
#include <type_traits>

namespace tt::native::anim {

// ---- classes ----------------------------------------------------------------------------------------------------------------
constexpr uint32_t kTranslation = 0x82027BBCu, kRotation = 0x82027C14u;  // DOFs
constexpr uint32_t kConstant = 0x8204F9D4u, kConstantQuat = 0x8204FA1Cu, kFloats = 0x8204F86Cu, kPacked = 0x8204FAACu;  // curves
// A DOF's virtual functions, as byte offsets into the vtable.
constexpr uint32_t kSampleTrack = 16, kCopyFrom = 24, kBlendFrom = 28, kReset = 52, kGetVector = 56, kGetQuat = 60, kSetVector = 68, kSetMatrixQuat = 72;

// Keeps a value in a register: GCC would make a constant anew at every use in a loop (two instructions and more, or a load), and
// would work out a pointer once more for each way it is used.
template <class T>
TT_INLINE T held(T v) {
#if defined(__aarch64__)
  if constexpr (std::is_same_v<T, float> || std::is_same_v<T, f4>) __asm__("" : "+w"(v));
  else __asm__("" : "+r"(v));
#endif
  return v;
}

TT_INLINE uint64_t ld64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return __builtin_bswap64(v);
}
// A DOF's first eight bytes in one load: the vtable above, flags, type and id below.
TT_INLINE uint32_t ClassOf(uint64_t head) { return uint32_t(head >> 32); }
TT_INLINE uint32_t KeyOf(uint64_t head) { return uint32_t(head) & 0xFFFFFFu; }

// object->vtable[slot](object, r4, r5, f1), for real, on a stack `frame` bytes below the caller's. Returns r3.
[[gnu::noinline, gnu::cold]] inline uint32_t CallVirtual(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t slot, uint32_t r4, uint32_t r5,
                                                         double f1, uint32_t frame) {
  const uint64_t sp = ctx.r1.u64;
  ctx.r1.u64 = uint32_t(sp) - frame;
  ctx.r3.u64 = object, ctx.r4.u64 = r4, ctx.r5.u64 = r5, ctx.r6.u64 = 0;
  ctx.f1.f64 = f1;
  REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, object)) + slot)));
  ctx.r1.u64 = sp;
  return ctx.r3.u32;
}

// Marks the page of one aligned store.
TT_INLINE void CardOf(uint8_t* base, uint32_t ea) {
#if defined(BLUR_CARD_RUN_ALL_PAGES)
  card(base, ea, 1);
#else
  ::banjo::hot::CardPage(base, ea >> 12);
#endif
}

// ---- scalars ------------------------------------------------------------------------------------------------------------------
TT_INLINE float fused(float a, float b, float c) { return __builtin_fmaf(a, b, c); }  // fmadds: one rounding

#if defined(__aarch64__)
TT_INLINE int32_t FloorToInt(double t) {
  int32_t i;
  __asm__("fcvtms %w0, %d1" : "=r"(i) : "w"(t));
  return i;
}
#else
TT_INLINE int32_t FloorToInt(double t) { return int32_t(rex::ppc::fctiwz(std::floor(t))); }
#endif

// ---- curves -------------------------------------------------------------------------------------------------------------------
constexpr float kNearOne = 0x1.ff7ceep-1f, kNearZero = 0x1.0624dep-10f;  // 0.999, 0.001: closer than that is on the sample
constexpr float kUnpack = 0x1.002406p-16f;                              // 1 / 65500, as the image has it (0x37801203)

// Where a time falls among the samples of a curve with `count` of them (held at both ends).
enum Reading : uint32_t {
  kOne,   // on a sample
  kTwo,   // between two
  kHeld,  // between two that are the same one: the time lies beyond an end
};
struct Place {
  int32_t first;   // the sample needed, or the first of two
  float fraction;  // on to the next one
  Reading reading;
};
TT_INLINE Place Locate(double time, uint32_t count) {
  const int32_t i = FloorToInt(time), last = int32_t(count) - 1;
  const float fraction = float(time - double(float(i)));
  const bool next = fraction > kNearOne;
  const int32_t k = int32_t(uint32_t(i) + uint32_t(next));
  const Reading reading = next || !(fraction > kNearZero) ? kOne : i < 0 || i >= last ? kHeld : kTwo;
  return {k < 0 ? 0 : k > last ? last : k, fraction, reading};
}

struct Two {
  float a, b;
};
#if defined(__aarch64__)
TT_INLINE float32x2_t Pair(const uint8_t* p) { return vreinterpret_f32_u8(vrev32_u8(vld1_u8(p))); }
TT_INLINE float32x2_t Unpack(uint8x8_t bytes, const uint8_t* curve, float unpack) {
  const float32x2_t v = vcvt_f32_u32(vget_low_u32(vmovl_u16(vreinterpret_u16_u8(vrev16_u8(bytes))))), scale_bias = Pair(curve + 16);
  return vfma_n_f32(vdup_lane_f32(scale_bias, 1), vmul_lane_f32(v, scale_bias, 0), unpack);
}
// Two packed samples side by side, unpacked together; one of them.
TT_INLINE Two Unpacked(const uint8_t* s, const uint8_t* curve, float unpack = kUnpack) {
  const float32x2_t r = Unpack(vreinterpret_u8_u32(vld1_lane_u32(reinterpret_cast<const uint32_t*>(s), vdup_n_u32(0), 0)), curve, unpack);
  return {vget_lane_f32(r, 0), vget_lane_f32(r, 1)};
}
TT_INLINE float UnpackedOne(const uint8_t* s, const uint8_t* curve, float unpack = kUnpack) {
  return vget_lane_f32(Unpack(vreinterpret_u8_u16(vld1_dup_u16(reinterpret_cast<const uint16_t*>(s))), curve, unpack), 0);
}
TT_INLINE Two Floats(const uint8_t* s) {
  const float32x2_t r = Pair(s);
  return {vget_lane_f32(r, 0), vget_lane_f32(r, 1)};
}
#else
TT_INLINE float UnpackedOne(const uint8_t* s, const uint8_t* curve, float unpack = kUnpack) { return fused(ldf(curve + 16) * float(ld16(s)), unpack, ldf(curve + 20)); }
TT_INLINE Two Unpacked(const uint8_t* s, const uint8_t* curve, float unpack = kUnpack) { return {UnpackedOne(s, curve, unpack), UnpackedOne(s + 2, curve, unpack)}; }
TT_INLINE Two Floats(const uint8_t* s) { return {ldf(s), ldf(s + 4)}; }
#endif
TT_INLINE float Between(Two v, float fraction) { return fused(v.b - v.a, fraction, v.a); }

// ---- bones -------------------------------------------------------------------------------------------------------------------
// The table entry found last. A frame's DOFs are posed one after the other in the order of their ids, and the table is sorted by
// id: the bone asked for next is in the next entry (277 of 299 in a match's frame) or up to eleven further on (20 of the other 22).
// A hint only: it is checked, so any thread may leave any value here.
struct Finder {
  std::atomic<uint32_t> last{0};
};

// The next entry was another bone's: the table's first one (a frame's translations begin there, and its rotations again), a few
// more behind the next one, and only then the game's binary search over the whole table (the same probes in the same order; which
// way it turns is worked out, not branched on: that branch would be wrong every other time).
[[gnu::noinline]] inline int32_t Search(const uint8_t* table, int32_t count, uint32_t id, Finder& finder) {
  const auto found = [&](int32_t at, uint32_t entry) {
    finder.last.store(uint32_t(at), std::memory_order_relaxed);
    return int32_t(entry & 0xFFFFu);
  };
  if (count == 0) return -1;
  if (const uint32_t first = ld32(table); first >> 16 == id) return found(0, first);
  const int64_t from = int64_t(finder.last.load(std::memory_order_relaxed)) + 2, to = from + 12 < count ? from + 12 : count;
  for (int64_t i = from; i < to; ++i) {
    const uint32_t entry = held(ld32(table + 4 * i));  // (held: GCC would make a vector loop of these few)
    if (entry >> 16 < id) [[likely]] continue;
    if (entry >> 16 == id) return found(int32_t(i), entry);
    break;
  }
  int32_t low = 0, high = count - 1;
  while (low <= high) {
    const int32_t mid = (low + high) >> 1;
    const uint32_t entry = ld32(table + 4 * size_t(mid)), have = entry >> 16;
    if (have == id) return found(mid, entry);
    const int32_t below = held(-int32_t(id < have));  // all ones or none
    high += (mid - 1 - high) & below;
    low += (mid + 1 - low) & ~below;
  }
  return -1;
}
// The bone called `id`, or -1. (A table is sorted and names an id once: wherever it is found, the game's search would have ended
// there too.)
TT_INLINE int32_t FindBone(uint8_t* base, const uint8_t* skeleton, uint32_t id, Finder& finder) {
  if (!(skeleton[23] & 2)) [[unlikely]] return int32_t(id);
  const uint8_t* const table = at(base, ld32(skeleton + 24));
  const uint32_t count = ld16(skeleton + 28), next = finder.last.load(std::memory_order_relaxed) + 1;
  if (next < count) [[likely]] {
    const uint32_t entry = ld32(table + 4 * size_t(next));
    if (entry >> 16 == id) [[likely]] {
      finder.last.store(next, std::memory_order_relaxed);
      return int32_t(entry & 0xFFFFu);
    }
  }
  return Search(table, int32_t(count), id, finder);
}

}  // namespace tt::native::anim
