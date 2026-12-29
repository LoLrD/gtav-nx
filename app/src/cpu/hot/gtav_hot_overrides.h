#pragma once

#include <chrono>
#include <cstdint>
#include <cstring>

#include <rex/cvar.h>

REXCVAR_DECLARE(bool, gtav_ptx_collision_skip);
REXCVAR_DECLARE(int32_t, gtav_ptx_collision_check);
REXCVAR_DECLARE(int32_t, gtav_ptx_trace_us);
REXCVAR_DECLARE(int32_t, gtav_ptx_polygon_check);

REX_EXTERN(__imp__sub_83192868);
REX_EXTERN(__imp__sub_831804F0);

namespace gtav::ptx {

void NoteCollisionCheck(bool skipped, bool changed, uint64_t fast_ns, uint64_t original_ns);
void NoteEmitter(uint32_t emitter, uint64_t ns, uint64_t collision_ns, uint32_t calls, uint32_t skipped);
void NotePolygonCheck(bool miss, bool original_miss);

struct Trace {
  uint64_t collision_ns = 0;
  uint32_t calls = 0;
  uint32_t skipped = 0;
};
inline thread_local Trace t_trace;

constexpr uint32_t kParticleBytes = 256;
inline constexpr uint32_t kConstants = 0x820A9ADCu;

bool NoHit(PPCContext& ctx, uint8_t* base, uint32_t constants);
bool PolygonMiss(PPCContext& ctx, uint8_t* base, uint32_t constants);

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
  const bool skipped = NoHit(ctx, base, kConstants);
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

namespace banjo::hand::n_831804F0 {
template <class S>
[[gnu::always_inline]] inline bool Native(PPCContext& __restrict ctx, uint8_t* base, [[maybe_unused]] S& s) {
  if (!REXCVAR_GET(gtav_ptx_collision_skip)) return false;
  const bool miss = gtav::ptx::PolygonMiss(ctx, base, gtav::ptx::kConstants);
  if (const int32_t every = REXCVAR_GET(gtav_ptx_polygon_check); every > 0) [[unlikely]] {
    thread_local uint32_t tick = 0;
    if (++tick % uint32_t(every) == 0) {
      PPCContext original = ctx;
      rex::ppc::CallGuest(&__imp__sub_831804F0, original, base);
      gtav::ptx::NotePolygonCheck(miss, original.r3.u32 == 0);
    }
  }
  if (!miss) return false;
  ctx.r3.u64 = 0;
  return true;
}
}  // namespace banjo::hand::n_831804F0

namespace banjo::hot::n_83192868 {
inline void Native(PPCContext& ctx, uint8_t* base);
inline void Entry(PPCContext& ctx, uint8_t* base);
}

namespace banjo::hot::n_8319D268 {
inline void Native(PPCContext& ctx, uint8_t* base);
inline void Entry(PPCContext& ctx, uint8_t* base);
}

namespace banjo::hot {
template <>
[[gnu::always_inline]] inline bool TryCustomOverride<&n_83192868::Native>(PPCContext& ctx, uint8_t* base) {
  if (!REXCVAR_GET(gtav_ptx_collision_skip)) return false;
  if (gtav::ptx::CheckNow()) [[unlikely]] return gtav::ptx::Checked(ctx, base);
  if (REXCVAR_GET(gtav_ptx_trace_us) > 0) [[unlikely]] {
    using Clock = std::chrono::steady_clock;
    const Clock::time_point t0 = Clock::now();
    const bool skipped = gtav::ptx::NoHit(ctx, base, gtav::ptx::kConstants);
    if (!skipped) n_83192868::Entry(ctx, base);
    gtav::ptx::t_trace.collision_ns +=
        uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
    ++gtav::ptx::t_trace.calls;
    gtav::ptx::t_trace.skipped += skipped;
    return true;
  }
  return gtav::ptx::NoHit(ctx, base, gtav::ptx::kConstants);
}

template <>
[[gnu::always_inline]] inline bool TryCustomOverride<&n_8319D268::Native>(PPCContext& ctx, uint8_t* base) {
  if (REXCVAR_GET(gtav_ptx_trace_us) <= 0) [[likely]] return false;
  using Clock = std::chrono::steady_clock;
  const uint32_t emitter = ctx.r3.u32;
  const gtav::ptx::Trace before = gtav::ptx::t_trace;
  const Clock::time_point t0 = Clock::now();
  n_8319D268::Entry(ctx, base);
  const uint64_t ns = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - t0).count());
  const gtav::ptx::Trace& after = gtav::ptx::t_trace;
  gtav::ptx::NoteEmitter(emitter, ns, after.collision_ns - before.collision_ns, after.calls - before.calls,
                         after.skipped - before.skipped);
  return true;
}
}  // namespace banjo::hot
