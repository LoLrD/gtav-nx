// sub_82249590 - an animation clip sampled into a frame: every DOF of the frame gets the clip's value at a time.
//
//   r3 = the clip, f1 = the time in seconds, r5 = the frame, r6 (byte) = take the nearest whole sample, r7 (byte) = put DOFs
//   the clip has no track for at rest. Returns r3 = 1 if every DOF had a track. (The objects: anim_frame.h.)
//
//     t = time * (frames - 1) / length                  (r6: rounded to a whole number)
//     for each DOF: a track of the same key?   value = the track's curves at t      no?   value = 0 0 0, or 0 0 0 1
//
// Both lists are sorted by key, so one walk joins them. A match's frame has 299 DOFs and its clip 102 tracks, 65 of them the
// frame's: most DOFs go to rest. The game makes two or three virtual calls a DOF (DOF, curves, each curve's samples) and
// works the time out anew for every curve (floor, fraction, which samples, held at the ends): about 100 times for the same t.
//
// Here:
//   - The time is placed once: all curves of a clip have the clip's number of samples (checked at each curve). Whether one
//     sample is read or two is then the same for the whole call, so the walk exists once for each.
//   - Vtable and key of a DOF are one eight-byte load. The classes (two of DOFs, four of curves) are known by their vtables:
//     rest is one store, a constant quaternion one load and one store, a packed curve three loads and a few vector steps
//     (both samples unpacked as one vector), with nothing written to memory in between and read back.
//   - The store cards are marked once, for the block the DOFs lie in.
// A track of a kind no recording has (four component curves, a class not listed) is sampled by the game's own function.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// 299 DOFs from 102 tracks 16,732 to 18,712 cycles against 3,960 to 4,543 (24 %); 301 from 185 tracks
// 20,344 against 7,425 (36 %); 2 DOFs 657 against 193.
#pragma once
#include "cpu/hot/natives/anim_frame.h"

namespace tt::native {

namespace clip_82249590 {
using namespace anim;

struct Sampler {
  uint32_t offset2, offset4;  // where the first sample lies in a packed curve's data, in a float curve's
  uint32_t count;             // samples a curve must have
  float fraction;
  float unpack;       // kUnpack
  uint32_t constant;  // kConstant
};

// One component's curve at the time. `known` becomes false (and the value has no meaning) for a class not known here or another
// number of samples than the clip's. The curves' vtables lie together: known by their distance from one of them.
template <bool kPair>
TT_INLINE float Component(uint8_t* base, uint32_t ea, const Sampler& s, bool& known) {
  const uint8_t* const curve = at(base, ea);
  const uint32_t kind = ld32(curve) - s.constant;
  if (kind == 0) return ldf(curve + 8);
  const uint64_t samples = ld64(curve + 8);  // where they are, how many, two bytes of nothing
  if ((uint32_t(samples) >> 16) != s.count || (kind != kPacked - kConstant && kind != kFloats - kConstant)) [[unlikely]] {
    known = false;
    return 0.0f;
  }
  const uint8_t* const data = at(base, uint32_t(samples >> 32));
  if (kind == kPacked - kConstant) [[likely]] {
    if constexpr (kPair) return Between(Unpacked(data + s.offset2, curve, s.unpack), s.fraction);
    else return UnpackedOne(data + s.offset2, curve, s.unpack);
  }
  if constexpr (kPair) return Between(Floats(data + s.offset4), s.fraction);
  else return ldf(data + s.offset4);
}

// The quaternion of x, y, z: w = sqrt(1 - |xyz|2), or xyz made unit and w = 0 if it is longer than one.
TT_INLINE f4 WithW(float x, float y, float z) {
  const float n = fused(z, z, fused(x, x, y * y));
  if (n > 1.0f) [[unlikely]] {
    const float k = 1.0f / __builtin_sqrtf(n);
    return make(x * k, y * k, z * k, 0.0f);
  }
  return make(x, y, z, __builtin_sqrtf(1.0f - n));
}

// The track's value into the DOF. false: nothing written, the game's own function is to do it.
template <bool kPair>
TT_INLINE bool Sample(uint8_t* base, bool rotation, uint8_t* value, const uint8_t* track, uint32_t shape, const Sampler& s) {
  const uint8_t* const curves = at(base, ld32(track + 4));
  const uint32_t first = ld32(curves);
  if (rotation && shape == 0) {
    const uint8_t* const curve = at(base, first);
    if (ld32(curve) - s.constant != kConstantQuat - kConstant) [[unlikely]] return false;
    straw(value, ldraw(curve + 16));
    return true;
  }
  if (shape != (rotation ? 2u : 1u)) [[unlikely]] return false;
  bool known = true;
  const float x = Component<kPair>(base, first, s, known);
  const float y = Component<kPair>(base, ld32(curves + 4), s, known);
  const float z = Component<kPair>(base, ld32(curves + 8), s, known);
  if (!known) [[unlikely]] return false;
  if (rotation) {
    st(value, WithW(x, y, z));
  } else {
    stf(value, x), stf(value + 4, y), stf(value + 8, z);  // the fourth word is not the clip's
  }
  return true;
}

enum Way { kOneSample, kTwoSamples, kTheGames };

template <Way kWay>
[[gnu::noinline]] uint32_t Walk(PPCContext& ctx, uint8_t* base, const uint8_t* clip, uint32_t frame_list, uint32_t count, float t, Sampler s, bool rest) {
  const uint32_t rotation = held(__builtin_bswap32(kRotation)), translation = held(__builtin_bswap32(kTranslation));  // as in memory
  const f4 identity = held(simde_mm_castsi128_ps(simde_mm_setr_epi32(0, 0, 0, int(__builtin_bswap32(0x3F800000u)))));
  s.unpack = held(kUnpack), s.constant = held(kConstant), s.fraction = held(s.fraction);

  const uint8_t* tracks = at(base, ld32(clip + 36));
  const uint8_t* const tracks_end = tracks + 4 * size_t(ld16(clip + 40));
  uint32_t track = 0, track_word = 0, track_key = 0;
  // The next track, its key in the order of the DOFs'; behind the last one a key greater than any.
  const auto next_track = [&]() __attribute__((always_inline)) {
    track_key = ~0u;
    if (tracks == tracks_end) return;
    track = ld32(tracks), tracks += 4;
    track_word = ld32(at(base, track));
    track_key = ((track_word >> 8) & 0xFFFF0000u) | (track_word & 0xFFFFu);
  };
  next_track();

  const uint8_t* const list = at(base, frame_list);
  const uint8_t* const list_end = list + 4 * size_t(count);
  uint32_t found = 0, reach = 0;
  for (const uint8_t* p = list; p != list_end; p += 4) {
    const uint32_t ea = ld32(p);
    uint8_t* const dof = held(at(base, ea));
    uint64_t head;
    std::memcpy(&head, dof, 8);
    const uint32_t kind = uint32_t(head), key = KeyOf(__builtin_bswap64(head));
    reach |= ea - frame_list;
    while (track_key < key) next_track();
    if (key != track_key) [[likely]] {
      if (!rest) continue;
      if (kind == rotation) [[likely]] {
        straw(dof + 16, identity);
      } else if (kind == translation) [[likely]] {
        std::memset(dof + 16, 0, 12);
      } else {
        CallVirtual(ctx, base, ea, kReset, 0, 0, t, 176);
      }
      continue;
    }
    if (kWay == kTheGames || (kind != rotation && kind != translation) ||
        !Sample<kWay == kTwoSamples>(base, kind == rotation, dof + 16, at(base, track), (track_word >> 20) & 15u, s)) [[unlikely]]
      CallVirtual(ctx, base, ea, kSampleTrack, 0, track, t, 176);
    ++found;
    next_track();
  }
  // The DOFs lie behind the list: no offset is greater than all of them or-ed together.
  if (reach < 0x100000u) [[likely]] {
    card(base, frame_list, reach + 32);
  } else {
    for (const uint8_t* p = list; p != list_end; p += 4) card(base, ld32(p) + 16, 16);
  }
  return found;
}

}  // namespace clip_82249590

inline bool n_82249590(PPCContext& ctx, uint8_t* base) {
  using namespace clip_82249590;
  ctx.fpscr.disableFlushMode();
  const uint8_t* const clip = at(base, ctx.r3.u32);
  const uint8_t* const frame = at(base, ctx.r5.u32);
  const uint32_t samples = ld16(clip + 10), count = ld16(frame + 12), list = ld32(frame + 8);
  const bool rest = ctx.r7.u8 != 0;
  const float a_second = float(int32_t(samples) - 1) / ldf(clip + 12);
  const float t = ctx.r6.u8 ? float(int32_t(rex::ppc::fctiwz(rex::ppc::FmaddsSingle(a_second, ctx.f1.f64, 0.5))))
                            : float(double(a_second) * ctx.f1.f64);
  const Place p = Locate(t, samples);
  const Sampler s{uint32_t(p.first) * 2, uint32_t(p.first) * 4, samples, p.fraction, kUnpack, kConstant};
  uint32_t found;
  if (samples == 0 || p.reading == kHeld) [[unlikely]] {
    found = Walk<kTheGames>(ctx, base, clip, list, count, t, s, rest);  // a time beyond an end: never recorded
  } else if (p.reading == kTwo) {
    found = Walk<kTwoSamples>(ctx, base, clip, list, count, t, s, rest);
  } else {
    found = Walk<kOneSample>(ctx, base, clip, list, count, t, s, rest);
  }
  ctx.r3.u64 = found == count;
  return true;
}

}  // namespace tt::native
