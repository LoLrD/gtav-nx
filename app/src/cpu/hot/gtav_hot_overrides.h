#pragma once

#include <chrono>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>

REXCVAR_DECLARE(bool, gtav_ptx_collision_skip);
REXCVAR_DECLARE(int32_t, gtav_ptx_collision_check);

REX_EXTERN(__imp__sub_83192868);

namespace gtav::ptx {

void NoteCollisionCheck(bool skipped, bool changed, uint64_t fast_ns, uint64_t original_ns);

constexpr uint32_t kParticleBytes = 256;

[[gnu::always_inline]] inline simde__m128 GuestVec(uint8_t* base, uint32_t address) {
  const uint32_t ea = address & ~0xFu;
  return simde_mm_castsi128_ps(REX_BSWAP128(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ea))));
}

[[gnu::always_inline]] inline bool AllLanes(simde__m128 mask) { return simde_mm_movemask_ps(mask) == 0xF; }

[[gnu::always_inline]] inline simde__m128 SplatInt(int32_t value) {
  return simde_mm_castsi128_ps(simde_mm_set1_epi32(value));
}

[[gnu::always_inline]] inline simde__m128 Refined(simde__m128 square, simde__m128 half) {
  simde__m128 r = REX_VRSQRTEFP(square);
  const simde__m128 t = simde_mm_mul_ps(square, simde_mm_mul_ps(r, r));
  r = REX_VMADDFP(r, REX_VNMSUBFP(half, t, half), r);
  return r;
}

[[gnu::always_inline]] inline simde__m128 ScaledRadius(uint8_t* base, uint32_t flags, uint32_t pos, simde__m128 radius) {
  simde__m128 scale;
  if ((flags & 1) || ((flags >> 2) & 1)) {
    const simde__m128i extent = simde_mm_castps_si128(GuestVec(base, pos + 64));
    const simde__m128 half = REX_VCFUX_N(simde_mm_set1_epi32(1), 1);
    const simde__m128i turned = simde_mm_alignr_epi8(extent, extent, 8);
    const simde__m128 a = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(extent, 0xFF));
    const simde__m128 b = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(extent, 0xAA));
    const simde__m128 c = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(turned, 0xFF));
    const simde__m128 d = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(turned, 0xAA));
    const simde__m128i ab = simde_mm_castps_si128(rex::ppc::vmx_max_ps(a, b));
    const simde__m128i cd = simde_mm_castps_si128(rex::ppc::vmx_max_ps(c, d));
    const simde__m128i merged = simde_mm_unpackhi_epi32(cd, ab);
    const simde__m128 pair = simde_mm_castsi128_ps(simde_mm_alignr_epi8(simde_mm_set1_epi32(0), merged, 8));
    const simde__m128 square = simde_mm_dp_ps(pair, pair, 0xFF);
    simde__m128 r = REX_VRSQRTEFP(square);
    const simde__m128 normal = simde_mm_cmpge_ps(square, SplatInt(0x00800000));
    const simde__m128 t = simde_mm_mul_ps(square, simde_mm_mul_ps(r, r));
    r = REX_VMADDFP(r, REX_VNMSUBFP(half, t, half), r);
    scale = simde_mm_and_ps(normal, simde_mm_mul_ps(square, r));
  } else if ((flags >> 1) & 1) {
    scale = simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(GuestVec(base, pos + 64)), 0x0));
  } else {
    scale = simde_mm_set1_ps(1.0f);
  }
  return rex::ppc::vmx_max_ps(simde_mm_mul_ps(scale, radius), SplatInt(0x3D4CCCCD));
}

inline bool NoHit(PPCContext& ctx, uint8_t* base) {
  const uint32_t self = ctx.r3.u32, arg = ctx.r4.u32;
  const uint32_t owner = uint32_t(REX_LOAD_D_U32(arg, 0)), part = uint32_t(REX_LOAD_D_U32(arg, 8));
  const uint32_t state = part + 16, pos = part + 96;
  const uint32_t set = uint32_t(REX_LOAD_D_U32(owner, 392));
  if (!set) return true;
  const uint32_t count = uint32_t(REX_LOAD_D_U16(set, 4));
  if (!count) return true;
  const uint32_t flags = uint32_t(REX_LOAD_D_U32(state, 64));
  if (!((flags >> 3) & 1)) return true;

  const simde__m128 half = REX_VCFUX_N(simde_mm_set1_epi32(1), 1);
  const simde__m128 two = rex::ppc::simde_mm_cvtepu32_ps_(simde_mm_set1_epi32(2));
  const simde__m128 zero = simde_mm_setzero_ps();
  ctx.fpscr.enableFlushMode();

  const simde__m128 velocity = GuestVec(base, pos + 48);
  const simde__m128 speed2 = simde_mm_dp_ps(velocity, velocity, 0xEF);
  const simde__m128 newp = GuestVec(base, pos + 16);
  const uint32_t ra = self + 96;
  const simde__m128i rv = REX_SHUFFLE_TABLE(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(ra & ~0xFu)),
                                            &VectorMaskL[(ra & 0xF) * 16]);
  const simde__m128 heading = simde_mm_mul_ps(velocity, Refined(speed2, half));
  const simde__m128 radius =
      ScaledRadius(base, flags, pos, simde_mm_castsi128_ps(simde_mm_shuffle_epi32(rv, 0xFF)));

  const simde__m128 oldp = GuestVec(base, pos);
  const simde__m128 moved = simde_mm_sub_ps(newp, oldp);
  const simde__m128 reach = simde_mm_mul_ps(two, radius);
  const simde__m128 moved2 = simde_mm_dp_ps(moved, moved, 0xEF);
  const simde__m128 inv = Refined(moved2, half);
  const simde__m128 normal = simde_mm_cmpge_ps(moved2, SplatInt(0x00800000));
  const simde__m128 length = simde_mm_and_ps(normal, simde_mm_mul_ps(moved2, inv));
  const bool swept = AllLanes(simde_mm_cmpgt_ps(length, reach));
  const simde__m128 lead = REX_VMADDFP(simde_mm_mul_ps(moved, inv), radius, newp);

  const uint32_t polys = uint32_t(REX_LOAD_D_U32(set, 0));
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t poly = polys + i * 64;
    const simde__m128 v0 = GuestVec(base, poly);
    const simde__m128 v1 = GuestVec(base, poly + 16);
    const simde__m128 v2 = GuestVec(base, poly + 32);
    const simde__m128i w0 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v0), 0x0);
    const simde__m128i w1 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v1), 0x0);
    const simde__m128i w2 = simde_mm_shuffle_epi32(simde_mm_castps_si128(v2), 0x0);
    const simde__m128 n = simde_mm_castsi128_ps(simde_mm_unpackhi_epi32(w1, simde_mm_unpackhi_epi32(w2, w0)));
    if (AllLanes(simde_mm_cmpge_ps(simde_mm_dp_ps(heading, n, 0xEF), zero))) continue;
    if (!swept) return false;
    const simde__m128 far = simde_mm_dp_ps(simde_mm_sub_ps(lead, v0), n, 0xEF);
    const simde__m128 near = simde_mm_dp_ps(simde_mm_sub_ps(oldp, v0), n, 0xEF);
    if (AllLanes(simde_mm_cmpgt_ps(zero, simde_mm_mul_ps(near, far)))) return false;
  }
  return true;
}

inline bool CheckNow() {
  thread_local uint32_t tick = 0;
  const int32_t every = REXCVAR_GET(gtav_ptx_collision_check);
  return every > 0 && ++tick % uint32_t(every) == 0;
}

inline bool Checked(PPCContext& ctx, uint8_t* base) {
  using Clock = std::chrono::steady_clock;
  const uint32_t part = uint32_t(REX_LOAD_D_U32(ctx.r4.u32, 8));
  uint8_t before[kParticleBytes];
  std::memcpy(before, REX_RAW_ADDR(part), kParticleBytes);
  const Clock::time_point t0 = Clock::now();
  const bool skipped = NoHit(ctx, base);
  const Clock::time_point t1 = Clock::now();
  __imp__sub_83192868(ctx, base);
  const Clock::time_point t2 = Clock::now();
  const bool changed = std::memcmp(before, REX_RAW_ADDR(part), kParticleBytes) != 0;
  NoteCollisionCheck(skipped, changed,
                     uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()),
                     uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(t2 - t1).count()));
  return true;
}

}  // namespace gtav::ptx

namespace banjo::hot::n_83192868 {
inline void Native(PPCContext& ctx, uint8_t* base);
}

namespace banjo::hot {
template <>
[[gnu::always_inline]] inline bool TryCustomOverride<&n_83192868::Native>(PPCContext& ctx, uint8_t* base) {
  if (!REXCVAR_GET(gtav_ptx_collision_skip)) return false;
  if (gtav::ptx::CheckNow()) [[unlikely]] return gtav::ptx::Checked(ctx, base);
  return gtav::ptx::NoHit(ctx, base);
}
}  // namespace banjo::hot
