#include "gtav_check_scope.h"
#include "gtav_cards.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc/func.h>
#include <rex/ppc/intrinsics.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#if defined(__aarch64__)
#include <arm_neon.h>
#endif
#if defined(__SWITCH__)
#include <switch.h>
#endif

#include <zstd.h>

#include "cpu/banjo_hot_common.h"

namespace {
#if defined(__aarch64__)
inline float32x4_t NrFma(float32x4_t a, float32x4_t b, float32x4_t c) {
#if defined(REX_VMX_FUSED_MADD)
  return vfmaq_f32(c, a, b);
#else
  return vaddq_f32(vmulq_f32(a, b), c);
#endif
}
inline float32x4_t NrFnms(float32x4_t a, float32x4_t b, float32x4_t c) {
#if defined(REX_VMX_FUSED_MADD)
  return vnegq_f32(vfmaq_f32(vnegq_f32(c), a, b));
#else
  return vreinterpretq_f32_u32(
      veorq_u32(vreinterpretq_u32_f32(vsubq_f32(vmulq_f32(a, b), c)), vdupq_n_u32(0x80000000u)));
#endif
}
inline simde__m128 NrFmaS(simde__m128 a, simde__m128 b, simde__m128 c) {
  return simde__m128_from_neon_f32(
      NrFma(simde__m128_to_neon_f32(a), simde__m128_to_neon_f32(b), simde__m128_to_neon_f32(c)));
}
inline float VlogefpEst(float x) {
#if defined(REX_VMX_FAST_ESTIMATES)
  const float32x4_t v = vdupq_n_f32(x);
  const uint32x4_t bits = vreinterpretq_u32_f32(v);
  const uint32x4_t expo = vandq_u32(vshrq_n_u32(bits, 23), vdupq_n_u32(0xFFu));
  float32x4_t m = vreinterpretq_f32_u32(vorrq_u32(vandq_u32(bits, vdupq_n_u32(0x007FFFFFu)), vdupq_n_u32(0x3F800000u)));
  const uint32x4_t big = vcgtq_f32(m, vdupq_n_f32(1.41421356f));
  m = vbslq_f32(big, vmulq_n_f32(m, 0.5f), m);
  const int32x4_t e = vsubq_s32(vsubq_s32(vreinterpretq_s32_u32(expo), vdupq_n_s32(127)), vreinterpretq_s32_u32(big));
  const float32x4_t t = vsubq_f32(m, vdupq_n_f32(1.0f));
  float32x4_t p = vdupq_n_f32(-1.457423121e-01f);
  p = vfmaq_f32(vdupq_n_f32(2.368895411e-01f), p, t);
  p = vfmaq_f32(vdupq_n_f32(-2.500694096e-01f), p, t);
  p = vfmaq_f32(vdupq_n_f32(2.867075801e-01f), p, t);
  p = vfmaq_f32(vdupq_n_f32(-3.600871861e-01f), p, t);
  p = vfmaq_f32(vdupq_n_f32(4.809394479e-01f), p, t);
  p = vfmaq_f32(vdupq_n_f32(-7.213571668e-01f), p, t);
  p = vfmaq_f32(vdupq_n_f32(1.442694783e+00f), p, t);
  float32x4_t r = vaddq_f32(vcvtq_f32_s32(e), vmulq_f32(p, t));
  const uint32x4_t zero = vceqq_u32(expo, vdupq_n_u32(0u));
  const uint32x4_t neg = vtstq_u32(bits, vdupq_n_u32(0x80000000u));
  const uint32x4_t top = vceqq_u32(expo, vdupq_n_u32(0xFFu));
  const uint32x4_t nan = vmvnq_u32(vceqq_f32(v, v));
  r = vbslq_f32(zero, vdupq_n_f32(-__builtin_inff()), r);
  r = vbslq_f32(vbicq_u32(neg, zero), vreinterpretq_f32_u32(vdupq_n_u32(0x7FC00000u)), r);
  r = vbslq_f32(vbicq_u32(top, neg), v, r);
  r = vbslq_f32(nan, vreinterpretq_f32_u32(vorrq_u32(bits, vdupq_n_u32(0x00400000u))), r);
  return vgetq_lane_f32(r, 0);
#else
  return log2f(x);
#endif
}
#endif
#if (defined(__aarch64__) || defined(_M_ARM64)) && defined(REX_VMX_FAST_ESTIMATES)
inline simde__m128 VrsqrtefpEst(simde__m128 x) {
  const float32x4_t v = simde__m128_to_neon_f32(x);
  const float32x4_t e0 = vrsqrteq_f32(v);
  float32x4_t e = vmulq_f32(e0, vrsqrtsq_f32(vmulq_f32(v, e0), e0));
#if !defined(REX_VMX_ESTIMATE_ONE_STEP)
  e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(v, e), e));
#endif
  const uint32x4_t special =
      vorrq_u32(vceqq_f32(e0, vdupq_n_f32(0.0f)), vceqq_f32(vabsq_f32(e0), vdupq_n_f32(__builtin_inff())));
  return simde__m128_from_neon_f32(vbslq_f32(special, e0, e));
}
inline simde__m128 VrefpEst(simde__m128 x) {
  const float32x4_t v = simde__m128_to_neon_f32(x);
  float32x4_t e = vrecpeq_f32(v);
  e = vmulq_f32(e, vrecpsq_f32(v, e));
#if !defined(REX_VMX_ESTIMATE_ONE_STEP)
  e = vmulq_f32(e, vrecpsq_f32(v, e));
#endif
  return simde__m128_from_neon_f32(e);
}
#else
inline simde__m128 VrsqrtefpEst(simde__m128 x) { return simde_mm_div_ps(simde_mm_set1_ps(1), simde_mm_sqrt_ps(x)); }
inline simde__m128 VrefpEst(simde__m128 x) { return simde_mm_div_ps(simde_mm_set1_ps(1), x); }
#endif
}  // namespace

REXCVAR_DEFINE_BOOL(gtav_native_rewrites, true, "GTAV",
                    "Native replacements of hot guest functions; off turns every gtav_nr_* one off");
REXCVAR_DEFINE_BOOL(gtav_nr_cards, true, "GTAV",
                    "Native replacements mark the store cards of the guest memory they write, as the guest code they "
                    "replace does; off draws stale cached copies of it");
REXCVAR_DEFINE_BOOL(gtav_nr_memcpy, true, "GTAV", "Native guest memcpy (sub_8378DEF8, sub_83773B60)");
REXCVAR_DEFINE_BOOL(gtav_nr_memset, true, "GTAV", "Native guest memset (sub_8378D940, sub_8378DAE0)");
REXCVAR_DEFINE_BOOL(gtav_nr_anim, true, "GTAV",
                    "Native animation curve evaluation (sub_8341DAA0)");
REXCVAR_DEFINE_BOOL(gtav_nr_unpack, true, "GTAV", "Native animation track unpacking (sub_8329BDA0)");
REXCVAR_DEFINE_BOOL(gtav_nr_volume, true, "GTAV",
                    "Native volume rasterization of boxes into a 4x4x6 cell grid (sub_8315B8D0)");
REXCVAR_DEFINE_BOOL(gtav_nr_quat, true, "GTAV", "Native animation Euler-to-quaternion curve evaluation (sub_83420D18)");
REXCVAR_DEFINE_BOOL(gtav_nr_cull, true, "GTAV", "Native triangle binning into the 12 occlusion tiles (sub_831665D8)");
REXCVAR_DEFINE_BOOL(gtav_nr_blend, true, "GTAV", "Native animation frame blending (sub_83441C48)");
REXCVAR_DEFINE_BOOL(gtav_nr_add_blend, true, "GTAV", "Native animation additive pose blending (sub_83445690)");
REXCVAR_DEFINE_BOOL(gtav_nr_constraint, true, "GTAV", "Native rigid-body constraint solver step (sub_833E8FC0)");
REXCVAR_DEFINE_BOOL(gtav_nr_bind_pass, true, "GTAV",
                    "Native binding of an effect pass: states, constants, textures and samplers of both shaders "
                    "(sub_832C54F8)");
REXCVAR_DEFINE_BOOL(gtav_nr_viewport, true, "GTAV", "Native world, view and projection products (sub_832BC380)");
REXCVAR_DEFINE_BOOL(gtav_nr_submit, true, "GTAV",
                    "Native submission of a model's mesh, every pass of its technique (sub_832B0DD0)");
REXCVAR_DEFINE_BOOL(gtav_nr_draw_model, true, "GTAV",
                    "Native walk over a model's meshes: frustum tests and bucket masks (sub_832B26C8)");
REXCVAR_DEFINE_BOOL(gtav_nr_bound, true, "GTAV", "Native sphere against box overlap test (sub_83585DE8)");
REXCVAR_DEFINE_BOOL(gtav_nr_pack, true, "GTAV", "Native packed-element sphere culling into a bitmask (sub_8358AE80)");
REXCVAR_DEFINE_BOOL(gtav_nr_pack_lengths, true, "GTAV",
                    "Native packed-element sphere culling that also writes the distances (sub_8358B310)");
REXCVAR_DEFINE_BOOL(gtav_nr_dispatch, true, "GTAV",
                    "Native per-entity scan phase dispatcher of scene traversal (sub_83594868): phase mask tests and "
                    "the result record, the phase visibility tests stay the game's");
REXCVAR_DEFINE_BOOL(gtav_nr_mix, true, "GTAV",
                    "Native voice mixer (sub_831CAF88): voice filter, fade and the ramped mix into the submix channels");
REXCVAR_DEFINE_BOOL(gtav_nr_ramp, true, "GTAV",
                    "Native ramped mix of 64 mono samples into four channels (sub_831B5F98)");
REXCVAR_DEFINE_BOOL(gtav_nr_hiz, true, "GTAV",
                    "Native occlusion test of a projected box against the 16x16-tile depth buffer (sub_83161530)");
REXCVAR_DEFINE_BOOL(gtav_nr_gather, true, "GTAV",
                    "Native skeleton local-pose gather and hierarchy transform (sub_83442200)");
REXCVAR_DEFINE_BOOL(gtav_nr_pow, true, "GTAV", "Native powf that evaluates only the lane it returns (sub_822F4E48)");
REXCVAR_DEFINE_BOOL(gtav_nr_resample, true, "GTAV",
                    "Native linear resampler of 16-bit wave data into float voices (sub_831BB3D8)");
REXCVAR_DEFINE_BOOL(gtav_nr_d3d_consts, true, "GTAV",
                    "Native D3D shader constant writes into the device shadow (sub_83811EF0 vertex, sub_83811FC8 pixel)");
REXCVAR_DEFINE_BOOL(gtav_nr_d3d_consts_changed, true, "GTAV",
                    "The native shader constant writes store and mark dirty only the groups of four registers whose "
                    "bytes change");
REXCVAR_DEFINE_BOOL(gtav_nr_anim_copy, true, "GTAV",
                    "Native animation pose conversion: local matrices, translations, rotations and scales (sub_83449860)");
REXCVAR_DEFINE_BOOL(gtav_nr_matquat, true, "GTAV",
                    "Native rotation matrix to quaternion conversion behind the fast entry of sub_8221E350");
REXCVAR_DEFINE_BOOL(gtav_nr_publish, true, "GTAV",
                    "Native ordered publication of scene traversal results (sub_83587E50): it yields the core while "
                    "it waits for earlier writers instead of spinning");
REXCVAR_DEFINE_INT32(gtav_nr_check, 0, "GTAV",
                     "Differential check: every Nth call of a replaced function runs both the native and the "
                     "original version and compares them, with timings, logged every 10 s (0 = off)");

REXCVAR_DEFINE_INT32(gtav_nr_check_delay, 0, "GTAV", "Seconds after start before gtav_nr_check begins");
REXCVAR_DEFINE_BOOL(gtav_nr_lzx, false, "GTAV", "Native LZX aligned-offset block decoder of XCompress (sub_837A0D88)");
REXCVAR_DEFINE_INT32(gtav_nr_lzx_check, 0, "GTAV",
                     "Every Nth sub_837A0D88 call runs both the native and the original decoder on the same input "
                     "and compares the window bytes, the decoder state and the result (0 = off)");
REXCVAR_DEFINE_BOOL(gtav_nr_lzx_stats, false, "GTAV",
                    "Time every sub_837A0D88 call and every archive stream call of sub_8378FB80, LZX and zstd apart, "
                    "and log calls, bytes and ns per byte every 10 s");

REX_EXTERN(__imp__sub_8378DEF8);
REX_EXTERN(__imp__sub_83773B60);
REX_EXTERN(__imp__sub_8378D940);
REX_EXTERN(__imp__sub_8378DAE0);
REX_EXTERN(__imp__sub_8329BDA0);
REX_EXTERN(__imp__sub_8315B8D0);
REX_EXTERN(__imp__sub_83420D18);
REX_EXTERN(__imp__sub_831665D8);
REX_EXTERN(__imp__sub_83441C48);
REX_EXTERN(__imp__sub_83445690);
REX_EXTERN(__imp__sub_833E8FC0);
REX_EXTERN(__imp__sub_832C54F8);
REX_EXTERN(__imp__sub_832BC380);
REX_EXTERN(__imp__sub_832B0DD0);
REX_EXTERN(__imp__sub_832B26C8);
REX_EXTERN(sub_832B22B0);
REX_EXTERN(sub_832BFA28);
REX_EXTERN(sub_83806720);
REX_EXTERN(sub_838067C0);
REX_EXTERN(sub_83806840);
REX_EXTERN(sub_8380A8D0);
REX_EXTERN(sub_83812190);
REX_EXTERN(sub_83812398);
REX_EXTERN(sub_826B9248);
REX_EXTERN(__imp__sub_8358AE80);
REX_EXTERN(__imp__sub_83442200);
REX_EXTERN(__imp__sub_822F4E48);
REX_EXTERN(__imp__sub_837A0D88);
REX_EXTERN(__imp__sub_8378FB58);
REX_EXTERN(__imp__sub_8378FB80);
REX_EXTERN(__imp__sub_8378FBA8);
REX_EXTERN(__imp__sub_8378FBD8);
REX_EXTERN(__imp__sub_8378FC28);
REX_EXTERN(__imp__sub_83811EF0);
REX_EXTERN(__imp__sub_83811FC8);
REX_EXTERN(__imp__sub_831BB3D8);
REX_EXTERN(__imp__sub_83449860);
REX_EXTERN(__imp__sub_831CAF88);
REX_EXTERN(__imp__sub_831B5F98);
REX_EXTERN(sub_831BC8B0);
REX_EXTERN(__imp__sub_8221E350);
REX_EXTERN(__imp__sub_8341DAA0);
REX_EXTERN(__imp__sub_83585DE8);
REX_EXTERN(__imp__sub_83587E50);
REX_EXTERN(__imp__sub_83594868);
REX_EXTERN(__imp__sub_83161530);
REX_EXTERN(__imp__sub_8358B310);
REX_EXTERN(sub_83587E50);
REX_EXTERN(sub_835882D8);
REX_EXTERN(sub_835884C0);
REX_EXTERN(sub_83588880);
REX_EXTERN(sub_83593DE8);
REX_EXTERN(sub_83593FC8);
REX_EXTERN(sub_83588B58);
REX_EXTERN(sub_83588A40);
REX_EXTERN(sub_831C86F8);
REX_EXTERN(sub_82210100);
REX_EXTERN(sub_8341DAA0);
REX_EXTERN(sub_83420D18);

namespace gtav {
void NotePublisher();
}

namespace {

#if REX_PLATFORM_WIN32 || (REX_PLATFORM_MAC && REX_ARCH_ARM64)
constexpr uint32_t kPhysOffset = 0x1000;
#else
constexpr uint32_t kPhysOffset = 0;
#endif

using gtav::MarkCards;

constexpr uint32_t kGuard = 64;
constexpr uint32_t kMaxChecked = 1u << 20;

inline uint8_t* Host(uint8_t* base, uint32_t a) {
  return base + a + (kPhysOffset && a >= 0xE0000000u ? kPhysOffset : 0u);
}

inline bool Flat(uint32_t a, uint32_t n) {
  const uint64_t end = uint64_t(a) + n;
  if (end > 0x100000000ull) return false;
  return !kPhysOffset || n == 0 || (a >= 0xE0000000u) == (uint32_t(end - 1) >= 0xE0000000u);
}

inline bool Overlap(uint32_t a, uint32_t b, uint32_t n) {
  return uint64_t(a) < uint64_t(b) + n && uint64_t(b) < uint64_t(a) + n;
}

inline uint32_t Be32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}

using Clock = std::chrono::steady_clock;

struct Stat {
  const char* name;
  std::atomic<uint64_t> checks{0};
  std::atomic<uint64_t> mismatches{0};
  std::atomic<uint64_t> inputs_changed{0};
  std::atomic<uint64_t> guard_hits{0};
  std::atomic<uint64_t> nan_only{0};
  std::atomic<uint64_t> native_ns{0};
  std::atomic<uint64_t> original_ns{0};
  std::atomic<uint32_t> logged{0};
};

Stat g_memcpy{"memcpy sub_8378DEF8"};
Stat g_memcpy2{"memcpy sub_83773B60"};
Stat g_memset{"memset sub_8378D940"};
Stat g_memset128{"memset128 sub_8378DAE0"};
Stat g_curve3{"curve3 sub_8341DAA0"};
Stat g_unpack{"unpack sub_8329BDA0"};
Stat g_volume{"volume sub_8315B8D0"};
Stat g_quat{"quat sub_83420D18"};
Stat g_cull{"cull sub_831665D8"};
Stat g_blend{"blend sub_83441C48"};
Stat g_bound{"bound sub_83585DE8"};
Stat g_pack{"pack sub_8358AE80"};
Stat g_gather{"gather sub_83442200"};
Stat g_pow{"pow sub_822F4E48"};
Stat g_lzx{"lzx sub_837A0D88"};
Stat g_vs_consts{"vs constants sub_83811EF0"};
Stat g_ps_consts{"ps constants sub_83811FC8"};
Stat g_resample{"resample sub_831BB3D8"};
Stat g_matquat{"matrix to quaternion sub_8221E350"};
Stat g_anim_copy{"anim pose sub_83449860"};
Stat g_pack_lengths{"pack with distances sub_8358B310"};
Stat g_dispatch{"scan dispatch sub_83594868"};
Stat g_mix{"voice mix sub_831CAF88"};
Stat g_hiz{"depth tile test sub_83161530"};
Stat g_ramp{"ramp mix sub_831B5F98"};
Stat g_add_blend{"add blend sub_83445690"};
Stat g_constraint{"constraint sub_833E8FC0"};
Stat g_bind_pass{"bind pass sub_832C54F8"};
Stat g_viewport{"viewport sub_832BC380"};
Stat g_submit{"submit mesh sub_832B0DD0"};
Stat g_model{"draw model sub_832B26C8"};

std::array<Stat*, 31> g_stats{&g_memcpy,  &g_memcpy2,   &g_memset,       &g_memset128, &g_curve3,     &g_unpack,
                              &g_volume,  &g_quat,      &g_cull,         &g_blend,     &g_bound,      &g_pack,
                              &g_gather,  &g_pow,       &g_lzx,          &g_vs_consts, &g_ps_consts,  &g_resample,
                              &g_matquat, &g_anim_copy, &g_pack_lengths, &g_dispatch,  &g_mix,        &g_hiz,
                              &g_ramp,    &g_add_blend, &g_constraint,   &g_bind_pass, &g_viewport,   &g_submit,
                              &g_model};

std::mutex g_report_mutex;
Clock::time_point g_report_at = Clock::now();
thread_local uint32_t t_tick = 0;

inline bool Enabled(bool flag) { return flag && REXCVAR_GET(gtav_native_rewrites); }

const Clock::time_point g_started = Clock::now();

inline bool CheckNow() {
  const int32_t every = REXCVAR_GET(gtav_nr_check);
  return every > 0 && !gtav::t_checks_running && ++t_tick % uint32_t(every) == 0 &&
         Clock::now() - g_started >= std::chrono::seconds(REXCVAR_GET(gtav_nr_check_delay));
}

uint64_t Ns(Clock::time_point a, Clock::time_point b) {
  return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(b - a).count());
}

void Report() {
  std::unique_lock lock(g_report_mutex, std::try_to_lock);
  if (!lock.owns_lock()) return;
  const auto now = Clock::now();
  if (now - g_report_at < std::chrono::seconds(10)) return;
  g_report_at = now;
  for (Stat* s : g_stats) {
    const uint64_t n = s->checks.load(std::memory_order_relaxed);
    if (!n) continue;
    const double native = double(s->native_ns.load(std::memory_order_relaxed)) / n;
    const double original = double(s->original_ns.load(std::memory_order_relaxed)) / n;
    REXLOG_INFO("[native-rewrites] {}: {} checked, {} mismatches, {} guard changes, {} NaN-payload-only, native "
                "{:.1f} ns, original {:.1f} ns, x{:.2f}, {} with inputs changed between the runs",
                s->name, n, s->mismatches.load(std::memory_order_relaxed),
                s->guard_hits.load(std::memory_order_relaxed), s->nan_only.load(std::memory_order_relaxed), native,
                original, native > 0 ? original / native : 0.0, s->inputs_changed.load(std::memory_order_relaxed));
  }
}

void Record(Stat& s, bool ok, bool guard_ok, uint64_t native_ns, uint64_t original_ns, const std::string& what) {
  s.checks.fetch_add(1, std::memory_order_relaxed);
  s.native_ns.fetch_add(native_ns, std::memory_order_relaxed);
  s.original_ns.fetch_add(original_ns, std::memory_order_relaxed);
  if (!guard_ok) s.guard_hits.fetch_add(1, std::memory_order_relaxed);
  if (!ok) s.mismatches.fetch_add(1, std::memory_order_relaxed);
  if ((!ok || !guard_ok) && s.logged.fetch_add(1, std::memory_order_relaxed) < 32)
    REXLOG_WARN("[native-rewrites] {} {}: {}", s.name, ok ? "guard bytes changed" : "MISMATCH", what);
  Report();
}

uint32_t Writable(uint32_t a, uint32_t n);

struct Guards {
  uint32_t lo_addr = 0, lo_n = 0, hi_addr = 0, hi_n = 0;
  std::array<uint8_t, kGuard> lo{}, hi{};

  void Take(uint8_t* base, uint32_t a, uint32_t n) {
    lo_n = std::min(a, kGuard);
    lo_addr = a - lo_n;
    if (!Flat(lo_addr, lo_n) || Writable(lo_addr, lo_n) != lo_n) lo_n = 0;
    hi_addr = a + n;
    hi_n = uint64_t(hi_addr) + kGuard <= 0x100000000ull && hi_addr >= a ? kGuard : 0;
    if (!Flat(hi_addr, hi_n)) hi_n = 0;
    hi_n = Writable(hi_addr, hi_n);
    std::memcpy(lo.data(), Host(base, lo_addr), lo_n);
    std::memcpy(hi.data(), Host(base, hi_addr), hi_n);
  }

  bool Same(uint8_t* base) const {
    return std::memcmp(lo.data(), Host(base, lo_addr), lo_n) == 0 &&
           std::memcmp(hi.data(), Host(base, hi_addr), hi_n) == 0;
  }

  std::string Describe(uint8_t* base) const {
    std::string out;
    for (uint32_t i = 0; i < lo_n; ++i)
      if (lo[i] != Host(base, lo_addr)[i]) {
        out += fmt::format(" below: {:08X} {:02X}->{:02X}", lo_addr + i, lo[i], Host(base, lo_addr)[i]);
        break;
      }
    for (uint32_t i = 0; i < hi_n; ++i)
      if (hi[i] != Host(base, hi_addr)[i]) {
        out += fmt::format(" above: +{} {:02X}->{:02X}", i, hi[i], Host(base, hi_addr)[i]);
        break;
      }
    return out;
  }
};

std::vector<uint8_t>& Scratch() {
  thread_local std::vector<uint8_t> buffer;
  return buffer;
}

void CheckCopy(Stat& s, PPCContext& ctx, uint8_t* base, PPCFunc* original) {
  const uint64_t r3 = ctx.r3.u64;
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, n = ctx.r5.u32;
  if (n > kMaxChecked) {
    original(ctx, base);
    return;
  }
  auto& want = Scratch();
  want.resize(n);
  Guards g;
  g.Take(base, dst, n);
  const auto t0 = Clock::now();
  std::memcpy(want.data(), Host(base, src), n);
  const auto t1 = Clock::now();
  original(ctx, base);
  const auto t2 = Clock::now();
  const bool ok = ctx.r3.u64 == r3 && std::memcmp(Host(base, dst), want.data(), n) == 0;
  const bool guard_ok = g.Same(base);
  Record(s, ok, guard_ok, Ns(t0, t1), Ns(t1, t2),
         ok && guard_ok ? std::string()
                        : fmt::format("dst {:08X} src {:08X} n {} r3 {:X}{} src beyond: {:02X}", dst, src, n,
                                      ctx.r3.u64, g.Describe(base), Host(base, src + n)[0]));
}

void CheckFill(Stat& s, PPCContext& ctx, uint8_t* base, PPCFunc* original, uint32_t n) {
  const uint64_t r3 = ctx.r3.u64;
  const uint32_t dst = ctx.r3.u32;
  const uint8_t c = uint8_t(ctx.r4.u32);
  if (n > kMaxChecked) {
    original(ctx, base);
    return;
  }
  auto& want = Scratch();
  want.resize(n);
  Guards g;
  g.Take(base, dst, n);
  const auto t0 = Clock::now();
  std::memset(want.data(), c, n);
  const auto t1 = Clock::now();
  original(ctx, base);
  const auto t2 = Clock::now();
  const bool ok = ctx.r3.u64 == r3 && std::memcmp(Host(base, dst), want.data(), n) == 0;
  const bool guard_ok = g.Same(base);
  Record(s, ok, guard_ok, Ns(t0, t1), Ns(t1, t2),
         ok && guard_ok ? std::string()
                        : fmt::format("dst {:08X} c {:02X} n {} r5 {} r3 {:X}{}", dst, c, n, ctx.r5.u32, ctx.r3.u64,
                                      g.Describe(base)));
}

std::atomic<int> g_crt_state{0};

bool CrtValid(uint8_t* base) {
  int state = g_crt_state.load(std::memory_order_relaxed);
  if (state == 0) [[unlikely]] {
    const uint32_t step = Be32(base, 0x839D5DAC), stride = Be32(base, 0x839D5DA8);
    state = step == 1 && stride == 16 ? 1 : 2;
    g_crt_state.store(state, std::memory_order_relaxed);
    if (state == 2)
      REXLOG_ERROR("[native-rewrites] CRT constants are {} and {} instead of 1 and 16: native memcpy/memset off", step,
                   stride);
  }
  return state == 1;
}

template <PPCFunc* Original>
inline void Copy(Stat& s, PPCContext& ctx, uint8_t* base) {
  const uint32_t dst = ctx.r3.u32, src = ctx.r4.u32, n = ctx.r5.u32;
  if (!Enabled(REXCVAR_GET(gtav_nr_memcpy)) || Overlap(dst, src, n) || !Flat(dst, n) || !Flat(src, n) ||
      !CrtValid(base)) {
    Original(ctx, base);
    return;
  }
  if (CheckNow()) [[unlikely]] {
    CheckCopy(s, ctx, base, Original);
    return;
  }
  std::memcpy(Host(base, dst), Host(base, src), n);
  MarkCards(base, dst, n);
}

inline uint64_t Load64At(uint8_t* base, uint32_t a) {
  uint64_t v;
  std::memcpy(&v, Host(base, a), 8);
  return __builtin_bswap64(v);
}

inline void Store64At(uint8_t* base, uint32_t a, uint64_t v) {
  v = __builtin_bswap64(v);
  std::memcpy(Host(base, a), &v, 8);
}

template <uint32_t Vectors>
[[gnu::always_inline]] inline bool StoreVectorsIfChanged(uint8_t* to, const uint8_t* from) {
  uint64_t now[Vectors * 2], next[Vectors * 2], differ = 0;
  std::memcpy(now, to, sizeof(now));
  std::memcpy(next, from, sizeof(next));
  for (uint32_t i = 0; i < Vectors * 2; ++i) differ |= now[i] ^ next[i];
  if (!differ) return false;
  std::memcpy(to, next, sizeof(next));
  return true;
}

[[gnu::always_inline]] inline uint64_t StoreChangedGroups(uint8_t* to, const uint8_t* from, uint32_t first,
                                                          uint32_t count) {
  uint64_t same = 0;
  for (uint32_t i = 0; i < count;) {
    const uint32_t group = (first + i) >> 2, run = std::min(4 - ((first + i) & 3), count - i);
    bool changed = false;
    if (run == 4) {
      changed = StoreVectorsIfChanged<4>(to + i * 16, from + i * 16);
    } else {
      for (uint32_t k = i; k < i + run; ++k) changed |= StoreVectorsIfChanged<1>(to + k * 16, from + k * 16);
    }
    if (!changed) same |= uint64_t(1) << (63 - group);
    i += run;
  }
  return same;
}

// The D3D runtime's shader constant writes (dev r3, first register r4, data r5, count r6, dirty bits r7): count
// float4s go to the device shadow at register r4 + bank_register (16-byte aligned stores), then the dirty bits are
// ORed into the 64-bit word at dev + dirty. The data is copied as it is (big-endian on both sides).
void SetConstants(Stat& s, PPCContext& ctx, uint8_t* base, PPCFunc* original, uint32_t bank_register,
                  uint32_t dirty) {
  const uint32_t dev = ctx.r3.u32, src = ctx.r5.u32;
  const uint32_t dst = (dev + ((ctx.r4.u32 + bank_register) << 4)) & ~15u;
  const uint64_t count = ctx.r6.u64;
  const uint32_t n = uint32_t(count) * 16, flag = dev + dirty;
  const bool changed_only = REXCVAR_GET(gtav_nr_d3d_consts_changed) && !(dev & 15);
  if (changed_only && count == 1 && Enabled(REXCVAR_GET(gtav_nr_d3d_consts)) && REXCVAR_GET(gtav_nr_check) <= 0 &&
      Flat(src, 16) && Flat(dst, 16) && Flat(flag, 8)) [[likely]] {
    if (!StoreVectorsIfChanged<1>(Host(base, dst), Host(base, src))) return;
    MarkCards(base, dst, 16);
    Store64At(base, flag, Load64At(base, flag) | ctx.r7.u64);
    MarkCards(base, flag, 8);
    return;
  }
  if (!Enabled(REXCVAR_GET(gtav_nr_d3d_consts)) || count > 512 || !Flat(dst, n) || !Flat(src, n) ||
      Overlap(dst, src, n) || (dev & 7) || !Flat(flag, 8)) {
    original(ctx, base);
    return;
  }
  if (CheckNow()) [[unlikely]] {
    auto& want = Scratch();
    want.resize(n);
    Guards g;
    g.Take(base, dst, n);
    const uint64_t r3 = ctx.r3.u64;
    const auto t0 = Clock::now();
    std::memcpy(want.data(), Host(base, src), n);
    const uint64_t want_dirty = Load64At(base, flag) | ctx.r7.u64;
    const auto t1 = Clock::now();
    original(ctx, base);
    const auto t2 = Clock::now();
    const uint64_t got_dirty = Load64At(base, flag);
    const bool ok = ctx.r3.u64 == r3 && got_dirty == want_dirty && std::memcmp(Host(base, dst), want.data(), n) == 0;
    const bool guard_ok = g.Same(base);
    Record(s, ok, guard_ok, Ns(t0, t1), Ns(t1, t2),
           ok && guard_ok ? std::string()
                          : fmt::format("dev {:08X} dst {:08X} src {:08X} n {} dirty {:016X} want {:016X}{}", dev, dst,
                                        src, n, got_dirty, want_dirty, g.Describe(base)));
    return;
  }
  if (changed_only && count && ctx.r4.u32 < 256 && ctx.r4.u32 + count <= 256) {
    const uint32_t first = ctx.r4.u32, last = first + uint32_t(count) - 1;
    const uint64_t covered = (~uint64_t(0) >> (first >> 2)) & (~uint64_t(0) << (63 - (last >> 2)));
    const uint64_t same = StoreChangedGroups(Host(base, dst), Host(base, src), first, uint32_t(count));
    if (same != covered) MarkCards(base, dst, n);
    if (const uint64_t dirty_groups = ctx.r7.u64 & ~same) {
      Store64At(base, flag, Load64At(base, flag) | dirty_groups);
      MarkCards(base, flag, 8);
    }
    return;
  }
  std::memcpy(Host(base, dst), Host(base, src), n);
  MarkCards(base, dst, n);
  Store64At(base, flag, Load64At(base, flag) | ctx.r7.u64);
  MarkCards(base, flag, 8);
}

#if defined(__aarch64__)
inline int64_t Fctidz(double v) {
  if (std::isnan(v) || v <= -9223372036854775808.0) return INT64_MIN;
  if (v >= 9223372036854775807.0) return INT64_MAX;
  return int64_t(v);
}

inline uint8x16_t GuestVector(uint8_t* base, uint32_t a) { return vld1q_u8(Host(base, a)); }

inline float32x4_t BeFloats(uint8x16_t be) { return vreinterpretq_f32_u8(vrev32q_u8(be)); }

inline uint8x16_t FloatsBe(float32x4_t v) { return vrev32q_u8(vreinterpretq_u8_f32(v)); }

inline uint8x16_t AddWordsBe(uint8x16_t a, uint8x16_t b) {
  return vrev32q_u8(vreinterpretq_u8_u32(
      vaddq_u32(vreinterpretq_u32_u8(vrev32q_u8(a)), vreinterpretq_u32_u8(vrev32q_u8(b)))));
}

// The voice resampler (count r3, 16-bit big-endian samples r6, float output r7, step f1, start f2): four outputs a
// step, each a linear blend of two neighbouring samples. The source index comes from a 16.48 fixed-point position, the
// fractions and the per-lane neighbours from a float position, and the pair of each lane is picked from the eight
// loaded samples by byte permutes whose control vectors are the game's (0x820AB710/20/30). Writes 4 floats a step to
// out (16 * steps bytes, big-endian), as the original stores them.
void ResampleInto(PPCContext& ctx, uint8_t* base, uint8_t* out, uint32_t steps) {
  const float f1 = float(ctx.f1.f64), f2 = float(ctx.f2.f64);
  const float k1 = std::bit_cast<float>(Be32(Host(base, 0x82048EB4u), 0));
  const float k2 = std::bit_cast<float>(Be32(Host(base, 0x820AB9C0u), 0));
  const double d = std::bit_cast<double>(Load64At(base, 0x820AB9B8u));
  const double scaled_step = double(float(ctx.f1.f64 * double(k1)));
  uint64_t fixed = uint64_t(Fctidz(double(float(ctx.f2.f64 * double(k2)))));
  const uint64_t fixed_step = uint64_t(Fctidz(scaled_step * d));
  const uint8x16_t sel_word = vandq_u8(GuestVector(base, 0x820AB710u), vdupq_n_u8(15));
  const uint8x16_t next_a = GuestVector(base, 0x820AB730u), next_b = GuestVector(base, 0x820AB720u);
  const float32x4_t lanes = BeFloats(GuestVector(base, 0x820E6500u));
  const float32x4_t four = vdupq_n_f32(4.0f);
  const float32x4_t step4 = vmulq_f32(vdupq_n_f32(f1), four);
  float32x4_t pos = NrFma(vdupq_n_f32(f1), lanes, vdupq_n_f32(f2));
  const float32x4_t scale = vdupq_n_f32(1.0f / 32768.0f);
  const uint32_t src = ctx.r6.u32;
  if (f1 == 1.0f && f2 == truncf(f2)) {
    for (uint32_t i = 0; i < steps; ++i) {
      const uint32_t index = uint32_t(fixed >> 48);
      fixed += fixed_step;
      const uint8_t* p = Host(base, uint32_t(src + ((index << 1) & 0xFFFFFFFEu)));
      const int16x4_t samples = vreinterpret_s16_u8(vrev16_u8(vld1_u8(p)));
      const float32x4_t val = vmulq_f32(vcvtq_f32_s32(vmovl_s16(samples)), scale);
      vst1q_u8(out + 16 * i, FloatsBe(val));
    }
    return;
  }
  for (uint32_t i = 0; i < steps; ++i) {
    const float32x4_t whole = vrndq_f32(pos);
    const uint32_t index = uint32_t(fixed >> 48);
    fixed += fixed_step;
    const uint8_t* p = Host(base, uint32_t(src + ((index << 1) & 0xFFFFFFFEu)));
    const int16x8_t samples = vreinterpretq_s16_u8(vrev16q_u8(vld1q_u8(p)));
    const float32x4_t frac = vsubq_f32(pos, whole);
    pos = vaddq_f32(pos, step4);
    const float32x4_t rel = vsubq_f32(whole, vdupq_laneq_f32(whole, 0));
    const float32x4_t lo = vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_low_s16(samples))), scale);
    const float32x4_t hi = vmulq_f32(vcvtq_f32_s32(vmovl_s16(vget_high_s16(samples))), scale);
    const uint8x16_t offsets = vrev32q_u8(vreinterpretq_u8_s32(vcvtq_s32_f32(vmulq_f32(rel, four))));
    const uint8x16_t picked = vqtbl1q_u8(offsets, sel_word);
    const uint8x16x2_t table = {FloatsBe(lo), FloatsBe(hi)};
    const float32x4_t a = BeFloats(vqtbl2q_u8(table, vandq_u8(AddWordsBe(picked, next_a), vdupq_n_u8(31))));
    const float32x4_t b = BeFloats(vqtbl2q_u8(table, vandq_u8(AddWordsBe(picked, next_b), vdupq_n_u8(31))));
    vst1q_u8(out + 16 * i, FloatsBe(NrFma(vsubq_f32(a, b), frac, b)));
  }
}

void Resample(PPCContext& ctx, uint8_t* base) {
  const uint32_t count = ctx.r3.u32;
  const uint32_t steps = count ? ((count - 1) >> 2) + 1 : 0;
  const uint32_t dst = ctx.r7.u32 & ~15u;
  if (!Enabled(REXCVAR_GET(gtav_nr_resample)) || !Flat(dst, 16 * steps) || steps > (1u << 16)) {
    __imp__sub_831BB3D8(ctx, base);
    return;
  }
  if (!steps) return;
  if (CheckNow()) [[unlikely]] {
    auto& want = Scratch();
    want.resize(16 * steps);
    Guards g;
    g.Take(base, dst, 16 * steps);
    const auto t0 = Clock::now();
    ResampleInto(ctx, base, want.data(), steps);
    const auto t1 = Clock::now();
    __imp__sub_831BB3D8(ctx, base);
    const auto t2 = Clock::now();
    const bool ok = std::memcmp(Host(base, dst), want.data(), 16 * steps) == 0;
    const bool guard_ok = g.Same(base);
    std::string what;
    if (!ok)
      for (uint32_t i = 0; i < 16 * steps; i += 4)
        if (std::memcmp(Host(base, dst) + i, want.data() + i, 4)) {
          what = fmt::format("float {} of {}: original {:08X} native {:08X} | count {} src {:08X} f1 {} f2 {}", i / 4,
                             4 * steps, Be32(Host(base, dst) + i, 0), Be32(want.data() + i, 0), count, ctx.r6.u32,
                             ctx.f1.f64, ctx.f2.f64);
          break;
        }
    Record(g_resample, ok, guard_ok, Ns(t0, t1), Ns(t1, t2), ok && guard_ok ? std::string() : what + g.Describe(base));
    return;
  }
  ResampleInto(ctx, base, Host(base, dst), steps);
  MarkCards(base, dst, 16 * steps);
}
#endif

}  // namespace

namespace gtav {
void NativeResample(PPCContext& ctx, uint8_t* base) {
#if defined(__aarch64__)
  Resample(ctx, base);
#else
  __imp__sub_831BB3D8(ctx, base);
#endif
}

}  // namespace gtav

REX_HOOK_RAW(sub_83811EF0) { SetConstants(g_vs_consts, ctx, base, __imp__sub_83811EF0, 120, 0); }

REX_HOOK_RAW(sub_83811FC8) { SetConstants(g_ps_consts, ctx, base, __imp__sub_83811FC8, 376, 8); }

REX_HOOK_RAW(sub_8378DEF8) { Copy<__imp__sub_8378DEF8>(g_memcpy, ctx, base); }

REX_HOOK_RAW(sub_83773B60) { Copy<__imp__sub_83773B60>(g_memcpy2, ctx, base); }

REX_HOOK_RAW(sub_8378D940) {
  const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32;
  if (!Enabled(REXCVAR_GET(gtav_nr_memset)) || !Flat(dst, n) || !CrtValid(base)) {
    __imp__sub_8378D940(ctx, base);
    return;
  }
  if (CheckNow()) [[unlikely]] {
    CheckFill(g_memset, ctx, base, __imp__sub_8378D940, n);
    return;
  }
  std::memset(Host(base, dst), int(ctx.r4.u32 & 0xFF), n);
  MarkCards(base, dst, n);
}

REX_HOOK_RAW(sub_8378DAE0) {
  const uint32_t dst = ctx.r3.u32, n = ctx.r5.u32 & ~127u;
  if (!Enabled(REXCVAR_GET(gtav_nr_memset)) || (dst & 127) || !Flat(dst, n)) {
    __imp__sub_8378DAE0(ctx, base);
    return;
  }
  if (CheckNow()) [[unlikely]] {
    CheckFill(g_memset128, ctx, base, __imp__sub_8378DAE0, n);
    return;
  }
  std::memset(Host(base, dst), int(ctx.r4.u32 & 0xFF), n);
  MarkCards(base, dst, n);
}

namespace {

struct Region {
  uint32_t addr;
  uint32_t size;
};

using RegsEqual = bool (*)(const PPCContext&, const PPCContext&);

inline bool IsNan(uint32_t bits) { return (bits & 0x7F800000u) == 0x7F800000u && (bits & 0x007FFFFFu); }

bool SameResult(const PPCContext& a, const PPCContext& b) { return a.r3.u64 == b.r3.u64 && a.r1.u64 == b.r1.u64; }

uint32_t Writable(uint32_t a, uint32_t n) {
  if (!a || !n) return 0;
  auto* heap = rex::system::kernel_memory()->LookupHeap(a);
  if (!heap) return 0;
  uint32_t ok = 0;
  while (ok < n) {
    const uint32_t p = a + ok;
    const uint32_t end = uint32_t(std::min<uint64_t>(uint64_t(a) + n, (uint64_t(p) | 0xFFF) + 1));
    const auto access = heap->QueryRangeAccess(p, end - 1);
    if (access != rex::memory::PageAccess::kReadWrite && access != rex::memory::PageAccess::kExecuteReadWrite) break;
    ok = end - a;
  }
  return ok;
}

void SaveRegions(uint8_t* base, const std::vector<Region>& regions, std::vector<uint8_t>& to) {
  size_t o = 0;
  for (const Region& r : regions) {
    std::memcpy(to.data() + o, Host(base, r.addr), r.size);
    o += r.size;
  }
}

void PutRegions(uint8_t* base, const std::vector<Region>& regions, const std::vector<uint8_t>& from) {
  size_t o = 0;
  for (const Region& r : regions) {
    std::memcpy(Host(base, r.addr), from.data() + o, r.size);
    o += r.size;
  }
}

template <class Native>
void Differential(Stat& s, PPCContext& ctx, uint8_t* base, PPCFunc* original, const std::vector<Region>& asked,
                  RegsEqual same, Native native, bool repeatable = false) {
  const gtav::CheckScope scope;
  thread_local std::vector<uint8_t> before, after_native, after_original, again;
  thread_local std::vector<Region> regions;
  regions.clear();
  for (const Region& r : asked) regions.push_back({r.addr, Writable(r.addr, r.size)});
  size_t total = 0;
  for (const Region& r : regions) total += r.size;
  before.resize(total);
  after_native.resize(total);
  after_original.resize(total);
  SaveRegions(base, regions, before);
  const PPCContext input = ctx;
  PPCContext mine = ctx;
  const auto t0 = Clock::now();
  native(mine, base);
  const auto t1 = Clock::now();
  SaveRegions(base, regions, after_native);
  PutRegions(base, regions, before);
  const auto t2 = Clock::now();
  original(ctx, base);
  const auto t3 = Clock::now();
  SaveRegions(base, regions, after_original);
  bool ok = same(mine, ctx), nan_only = false;
  std::string what;
  size_t o = 0;
  for (const Region& r : regions) {
    const uint8_t* got = after_original.data() + o;
    for (uint32_t i = 0; i < r.size && ok; ++i) {
      if (got[i] == after_native[o + i]) continue;
      const uint32_t w = i & ~3u;
      uint32_t want = 0, have = 0;
      for (uint32_t k = 0; k < 4 && w + k < r.size; ++k) {
        want = want << 8 | got[w + k];
        have = have << 8 | after_native[o + w + k];
      }
      if (IsNan(want) && IsNan(have)) {
        nan_only = true;
        i = w + 3;
        continue;
      }
      ok = false;
      what = fmt::format("byte {:08X}: original {:08X} native {:08X}", r.addr + i, want, have);
    }
    o += r.size;
  }
  if (!ok && what.empty()) what = fmt::format("registers: r3 {:X}/{:X}", ctx.r3.u64, mine.r3.u64);
  if (!ok && repeatable) {
    again.resize(total);
    PPCContext mine_again = input, original_again = input;
    PutRegions(base, regions, before);
    native(mine_again, base);
    SaveRegions(base, regions, again);
    const bool native_same = same(mine, mine_again) && again == after_native;
    PutRegions(base, regions, before);
    original(original_again, base);
    SaveRegions(base, regions, again);
    const bool original_same = same(ctx, original_again) && again == after_original;
    ctx = original_again;
    if (!native_same || !original_same) {
      ok = true;
      if (s.inputs_changed.fetch_add(1, std::memory_order_relaxed) < 8)
        REXLOG_WARN("[native-rewrites] {} inputs changed between the runs (native repeats {}, original repeats {}): {}",
                    s.name, native_same, original_same, what);
    }
  }
  if (nan_only) s.nan_only.fetch_add(1, std::memory_order_relaxed);
  if (!ok)
    what += fmt::format(" | in r3 {:08X} r4 {:08X} r5 {:08X} r6 {:08X} r7 {:08X}", input.r3.u32, input.r4.u32,
                        input.r5.u32, input.r6.u32, input.r7.u32);
  Record(s, ok, true, Ns(t0, t1), Ns(t2, t3), what);
}

#if defined(__aarch64__)

inline uint32_t Load32(uint8_t* base, uint32_t a) { return Be32(Host(base, a), 0); }

inline float32x4_t LoadV(uint8_t* base, uint32_t a) {
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(Host(base, a & ~15u))));
}

inline void StoreV(uint8_t* base, uint32_t a, float32x4_t v) {
  vst1q_u8(Host(base, a & ~15u), vrev32q_u8(vreinterpretq_u8_f32(v)));
}

inline uint32_t LvlxWord0(uint8_t* base, uint32_t ea) {
  const uint32_t sh = ea & 15;
  if (sh <= 12) return Be32(Host(base, ea), 0);
  uint32_t v = 0;
  for (uint32_t i = 0; i < 4; ++i) v = v << 8 | (i < 16 - sh ? Host(base, ea + i)[0] : 0u);
  return v;
}

inline uint16_t Load16(uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, Host(base, a), 2);
  return __builtin_bswap16(v);
}

inline float32x4_t MulAdd(float32x4_t a, float32x4_t b, float32x4_t c) { return NrFma(a, b, c); }

void Curve3(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t out = ctx.r3.u32, curves = ctx.r4.u32, src = ctx.r5.u32;
  const uint32_t n = Load32(base, curves + 4), knots = Load32(base, curves + 8);
  const uint32_t values = Load32(base, src), table = Load32(base, src + 4);
  const uint32_t groups = n >> 2, segments = knots - 1;
  uint32_t keys = curves + 16, data = curves + 16 + n * 4;
  float32x4_t ax = vdupq_n_f32(0.0f), ay = ax, az = ax;
  for (uint32_t g = 0; g < groups; ++g, keys += 16) {
    uint32_t e[4];
    for (uint32_t i = 0; i < 4; ++i) {
      const uint32_t at = Load16(base, table + 2u * Load16(base, keys + 4 * i)) + Load16(base, keys + 4 * i + 2);
      e[i] = LvlxWord0(base, values + at);
    }
    uint32x4_t raw = vld1q_u32(e);
    const float32x4_t t = vreinterpretq_f32_u32(vbicq_u32(raw, vceqq_u32(raw, vdupq_n_u32(0xFFFFFFFFu))));
    float32x4_t x = MulAdd(LoadV(base, data), t, LoadV(base, data + 48));
    float32x4_t y = MulAdd(LoadV(base, data + 16), t, LoadV(base, data + 64));
    float32x4_t z = MulAdd(LoadV(base, data + 32), t, LoadV(base, data + 80));
    data += 96;
    for (uint32_t k = 0; k < segments; ++k, data += 144) {
      const float32x4_t nx = MulAdd(LoadV(base, data + 48), t, LoadV(base, data + 96));
      const float32x4_t ny = MulAdd(LoadV(base, data + 64), t, LoadV(base, data + 112));
      const float32x4_t nz = MulAdd(LoadV(base, data + 80), t, LoadV(base, data + 128));
      x = vbslq_f32(vcgtq_f32(t, LoadV(base, data)), nx, x);
      y = vbslq_f32(vcgtq_f32(t, LoadV(base, data + 16)), ny, y);
      z = vbslq_f32(vcgtq_f32(t, LoadV(base, data + 32)), nz, z);
    }
    ax = vaddq_f32(ax, x);
    ay = vaddq_f32(ay, y);
    az = vaddq_f32(az, z);
  }
  StoreV(base, out, vpaddq_f32(vpaddq_f32(ax, ay), vpaddq_f32(az, vdupq_n_f32(0.0f))));
}

#endif

}  // namespace

void Curve3Original(PPCContext& ctx, uint8_t* base) { __imp__sub_8341DAA0(ctx, base); }

REX_HOOK_RAW(sub_8341DAA0) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_anim)) && Load32(base, ctx.r4.u32 + 8) != 0) {
    if (CheckNow()) [[unlikely]] {
      Differential(g_curve3, ctx, base, Curve3Original, {{ctx.r3.u32 & ~15u, 16}}, SameResult, Curve3);
      return;
    }
    Curve3(ctx, base);
    return;
  }
#endif
  __imp__sub_8341DAA0(ctx, base);
}

namespace {

#if defined(__aarch64__)

constexpr uint32_t kUnpackMasks = 0x820B48A0u;
constexpr uint64_t kUnpackMaxSteps = 1u << 20;
constexpr uint32_t kUnpackMaxPairs = 1u << 16;

struct UnpackSetup {
  uint32_t k;
  uint32_t q;
  uint32_t blocks;
  uint32_t rem32;
  uint64_t rem64;
  uint32_t pairs;
  uint32_t odd;
};

struct UnpackTrack {
  uint32_t obj;
  uint32_t pos;
  uint32_t cur;
  uint32_t next;
  uint32_t c;
  uint32_t mask;
  uint32_t high;
};

inline UnpackSetup UnpackPrepare(const PPCContext& ctx, uint8_t* base) {
  UnpackSetup s;
  s.k = Load32(base, ctx.r1.u32 + 84);
  const uint32_t idx = ctx.r6.u32;
  s.q = s.k ? idx / s.k : 0;
  s.blocks = s.k ? (s.k - 1 + ctx.r10.u32) / s.k : 0;
  s.rem64 = ctx.r6.u64 - uint64_t(int64_t(int32_t(s.q)) * int64_t(int32_t(s.k)));
  s.rem32 = uint32_t(s.rem64);
  s.pairs = ctx.r3.u32 >> 1;
  s.odd = ctx.r3.u32 & 1;
  return s;
}

inline bool UnpackRunnable(const UnpackSetup& s) {
  const uint64_t pair_steps = s.rem64 + 1;
  const uint64_t single_steps = (s.pairs ? uint64_t(s.rem32) : s.rem64) + 1;
  if (s.pairs > kUnpackMaxPairs) return false;
  if (s.pairs && (pair_steps == 0 || pair_steps > kUnpackMaxSteps)) return false;
  if (s.odd && (single_steps == 0 || single_steps > kUnpackMaxSteps)) return false;
  return true;
}

inline uint32_t UnpackBits(uint8_t* base, uint32_t obj, uint32_t pos) {
  uint64_t v;
  std::memcpy(&v, Host(base, obj + ((pos >> 3) & 0x1FFFFFFCu)), 8);
  v = __builtin_bswap64(v);
  return uint32_t(((v << 32) | (v >> 32)) >> (pos & 31));
}

inline uint32_t UnpackRice(uint8_t* base, UnpackTrack& t) {
  const uint32_t w1 = UnpackBits(base, t.obj, t.pos + t.c);
  const uint32_t w0 = UnpackBits(base, t.obj, t.pos);
  const uint32_t n = w1 ? uint32_t(__builtin_ctz(w1)) : 0xFFFFFFFFu;
  const uint32_t mag = (w0 & t.mask) | ((n << (t.c & 0x1F)) & t.high);
  const uint32_t sign = uint32_t(uint64_t(w1) >> ((n + 1) & 63)) & 1u;
  t.pos += n + uint32_t(mag != 0) + t.c + 1;
  return (mag ^ (0u - sign)) + sign;
}

inline void UnpackPair(uint8_t* base, UnpackTrack& x, UnpackTrack& y, uint64_t steps, uint32_t& px, uint32_t& py) {
  uint32_t vx = 0, vy = 0;
  for (uint64_t k = 0; k < steps; ++k) {
    vx += UnpackRice(base, x);
    vy += UnpackRice(base, y);
    px = x.cur;
    py = y.cur;
    x.cur += vx;
    y.cur += vy;
  }
}

inline void UnpackSingle(uint8_t* base, UnpackTrack& x, uint64_t steps, uint32_t& px) {
  uint32_t vx = 0;
  for (uint64_t k = 0; k < steps; ++k) {
    vx += UnpackRice(base, x);
    px = x.cur;
    x.cur += vx;
  }
}

inline UnpackTrack UnpackOpen(uint8_t* base, uint32_t obj, const UnpackSetup& s) {
  const uint32_t desc = Load32(base, obj + 4);
  const uint32_t a = desc & 0xFF, b = (desc >> 8) & 0xFF, c = (desc >> 16) & 0xFF;
  const uint32_t section_b = a * s.blocks + 128;
  const uint32_t pb = b * s.q + section_b;
  const uint32_t mask_b = Load32(base, kUnpackMasks + 4 * b);
  UnpackTrack t;
  t.obj = obj;
  t.pos = (UnpackBits(base, obj, a * s.q + 128) & Load32(base, kUnpackMasks + 4 * a)) + b * s.blocks + section_b;
  t.cur = UnpackBits(base, obj, pb) & mask_b;
  t.next = UnpackBits(base, obj, pb + b) & mask_b;
  t.c = c;
  t.mask = Load32(base, kUnpackMasks + 4 * c);
  t.high = (c & 0x20) ? 0u : 0xFFFFFFFFu;
  return t;
}

inline double UnpackFloat(uint8_t* base, uint32_t a) {
  const uint32_t bits = Load32(base, a);
  float f;
  std::memcpy(&f, &bits, 4);
  return double(f);
}

inline void UnpackStoreFloat(uint8_t* base, uint32_t a, float f) {
  uint32_t bits;
  std::memcpy(&bits, &f, 4);
  bits = __builtin_bswap32(bits);
  std::memcpy(Host(base, a), &bits, 4);
}

inline void UnpackStore32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(base, a), &v, 4);
}

inline uint32_t UnpackSlot(uint8_t* base, uint32_t table, uint32_t h) {
  return uint32_t(Load16(base, table + ((h >> 1) & 0x7FFFFFFEu))) + ((h << 2) & 0xCu);
}

inline float UnpackValue(uint32_t prev, uint32_t cur, double t, double scale, double offset) {
  const double c = double(float(double(int64_t(int32_t(cur)))));
  const double p = double(float(double(int64_t(int32_t(prev)))));
  const double d = double(float(c - p));
  const double l = double(float(std::fma(d, t, p)));
  return float(std::fma(l, scale, offset));
}

void Unpack8329BDA0(PPCContext& ctx, uint8_t* base) {
  const UnpackSetup s = UnpackPrepare(ctx, base);
  const uint32_t sp = ctx.r1.u32, out = ctx.r8.u32, table = ctx.r9.u32;
  const double t = ctx.f1.f64;
  const bool last = s.rem32 == s.k - 1;
  uint32_t obj = ctx.r4.u32, list = ctx.r5.u32;
  UnpackStore32(base, sp + 20, ctx.r3.u32);
  UnpackStore32(base, sp + 36, list);
  UnpackStore32(base, sp + 60, out);
  UnpackStore32(base, sp + 68, table);
  const uint64_t pair_steps = s.rem64 + 1;
  for (uint32_t i = 0; i < s.pairs; ++i) {
    const uint32_t obj2 = obj + (Load32(base, obj) << 2);
    UnpackTrack x = UnpackOpen(base, obj, s);
    UnpackTrack y = UnpackOpen(base, obj2, s);
    uint32_t px = 0, py = 0;
    UnpackPair(base, x, y, pair_steps, px, py);
    if (last) {
      x.cur = x.next;
      y.cur = y.next;
    }
    const double sx = UnpackFloat(base, obj + 8), ox = UnpackFloat(base, obj + 12);
    const double sy = UnpackFloat(base, obj2 + 8), oy = UnpackFloat(base, obj2 + 12);
    const uint32_t hx = Load16(base, list), hy = Load16(base, list + 2);
    list += 4;
    UnpackStore32(base, sp + 36, list);
    const uint32_t at_x = UnpackSlot(base, table, hx), at_y = UnpackSlot(base, table, hy);
    obj = obj2 + (Load32(base, obj2) << 2);
    UnpackStoreFloat(base, out + at_x, UnpackValue(px, x.cur, t, sx, ox));
    UnpackStoreFloat(base, out + at_y, UnpackValue(py, y.cur, t, sy, oy));
  }
  if (!s.odd) return;
  const uint64_t single_steps = (s.pairs ? uint64_t(s.rem32) : s.rem64) + 1;
  UnpackTrack x = UnpackOpen(base, obj, s);
  uint32_t px = 0;
  UnpackSingle(base, x, single_steps, px);
  if (last) x.cur = x.next;
  const uint32_t h = Load16(base, list);
  UnpackStoreFloat(base, out + UnpackSlot(base, table, h),
                   UnpackValue(px, x.cur, t, UnpackFloat(base, obj + 8), UnpackFloat(base, obj + 12)));
}

bool UnpackSpan(const PPCContext& ctx, uint8_t* base, const UnpackSetup& s, uint32_t& lo, uint32_t& size) {
  const uint32_t n = 2 * s.pairs + s.odd;
  if (!n) {
    lo = ctx.r8.u32;
    size = 0;
    return true;
  }
  uint32_t min_at = 0xFFFFFFFFu, max_at = 0;
  for (uint32_t i = 0; i < n; ++i) {
    const uint32_t at = UnpackSlot(base, ctx.r9.u32, Load16(base, ctx.r5.u32 + 2 * i));
    min_at = std::min(min_at, at);
    max_at = std::max(max_at, at);
  }
  lo = ctx.r8.u32 + min_at;
  size = max_at - min_at + 4;
  return size <= (1u << 20) && Flat(lo, size);
}

bool UnpackSameRegs(const PPCContext& a, const PPCContext& b) {
  return a.r1.u64 == b.r1.u64 && a.r8.u32 == b.r8.u32 && a.r9.u32 == b.r9.u32 && a.f1.u64 == b.f1.u64;
}

#endif

}  // namespace

REX_HOOK_RAW(sub_8329BDA0) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_unpack))) {
    const UnpackSetup s = UnpackPrepare(ctx, base);
    if (UnpackRunnable(s)) {
      if (!CheckNow()) [[likely]] {
        Unpack8329BDA0(ctx, base);
        return;
      }
      uint32_t lo = 0, size = 0;
      if (UnpackSpan(ctx, base, s, lo, size)) {
        Differential(g_unpack, ctx, base, __imp__sub_8329BDA0, {{ctx.r1.u32 + 20, 52}, {lo, size}}, UnpackSameRegs,
                     Unpack8329BDA0);
        return;
      }
    }
  }
#endif
  __imp__sub_8329BDA0(ctx, base);
}

namespace {

#if defined(__aarch64__)

inline void NrStore32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(base, a), &v, 4);
}

inline float32x4_t NrBits(uint32_t v) { return vreinterpretq_f32_u32(vdupq_n_u32(v)); }

inline float32x4_t NrNmsub(float32x4_t a, float32x4_t b, float32x4_t c) {
  return vreinterpretq_f32_u32(
      vreinterpretq_u32_f32(NrFnms(a, b, c)));
}

inline uint32x4_t NrGt(float32x4_t a, float32x4_t b) { return vcgtq_f32(a, b); }

inline uint32x4_t NrCell(float32x4_t q, float32x4_t x, float32x4_t y, float32x4_t z) {
  return vandq_u32(vandq_u32(NrGt(x, vdupq_laneq_f32(q, 0)), NrGt(y, vdupq_laneq_f32(q, 1))),
                   NrGt(z, vdupq_laneq_f32(q, 2)));
}

inline void NrVolumeCell(uint8_t* base, uint32_t at, float32x4_t x, float32x4_t y, float32x4_t z, float32x4_t w,
                         float32x4_t a0, float32x4_t a1, float32x4_t a2, float32x4_t a3) {
  uint8_t* p = Host(base, at);
  const float32x4_t c = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p)));
  const float32x4_t q = vsubq_f32(w, a3);
  const uint32x4_t m = vandq_u32(vandq_u32(NrGt(x, a0), NrGt(y, a1)), vandq_u32(NrGt(z, a2), NrGt(q, c)));
  vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(vbslq_f32(m, q, c))));
}

__attribute__((noinline)) void NrVolumeRows(uint8_t* base, uint32_t cell, const float32x4_t* rows, float32x4_t a0, float32x4_t a1,
                         float32x4_t a2, float32x4_t a3, float32x4x4_t d) {
  const float32x4_t x0 = vdupq_laneq_f32(rows[0], 0), y0 = vdupq_laneq_f32(rows[0], 1), z0 = vdupq_laneq_f32(rows[0], 2),
                    w0 = vdupq_laneq_f32(rows[0], 3);
  const float32x4_t x1 = vdupq_laneq_f32(rows[1], 0), y1 = vdupq_laneq_f32(rows[1], 1), z1 = vdupq_laneq_f32(rows[1], 2),
                    w1 = vdupq_laneq_f32(rows[1], 3);
  const float32x4_t x2 = vdupq_laneq_f32(rows[2], 0), y2 = vdupq_laneq_f32(rows[2], 1), z2 = vdupq_laneq_f32(rows[2], 2),
                    w2 = vdupq_laneq_f32(rows[2], 3);
  const float32x4_t x3 = vdupq_laneq_f32(rows[3], 0), y3 = vdupq_laneq_f32(rows[3], 1), z3 = vdupq_laneq_f32(rows[3], 2),
                    w3 = vdupq_laneq_f32(rows[3], 3);
  for (int t = 0; t < 6; ++t, cell += 512) {
    NrVolumeCell(base, cell, x0, y0, z0, w0, a0, a1, a2, a3);
    NrVolumeCell(base, cell + 16, x1, y1, z1, w1, a0, a1, a2, a3);
    NrVolumeCell(base, cell + 32, x2, y2, z2, w2, a0, a1, a2, a3);
    NrVolumeCell(base, cell + 48, x3, y3, z3, w3, a0, a1, a2, a3);
    a0 = vaddq_f32(a0, d.val[0]);
    a1 = vaddq_f32(a1, d.val[1]);
    a2 = vaddq_f32(a2, d.val[2]);
    a3 = vaddq_f32(a3, d.val[3]);
  }
}

void Native8315B8D0(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t keys = ctx.r3.u32, entries = ctx.r5.u32, grid = ctx.r6.u32;
  const int32_t count = ctx.r4.s32;
  NrStore32(base, ctx.r1.u32 + 36, entries);
  uint32_t guard = Load32(base, 0x83CC0540u);
  float32x4_t s17, s31;
  if (!(guard & 1)) {
    guard |= 1;
    NrStore32(base, 0x83CC0540u, guard);
    s17 = NrBits(LvlxWord0(base, 0x82023AD4u));
    StoreV(base, 0x83CC0530u, s17);
  } else {
    s17 = LoadV(base, 0x83CC0530u);
  }
  if (!(guard & 2)) {
    guard |= 2;
    NrStore32(base, 0x83CC0540u, guard);
    s31 = NrBits(LvlxWord0(base, 0x8206FC18u));
    StoreV(base, 0x83CC0520u, s31);
  } else {
    s31 = LoadV(base, 0x83CC0520u);
  }
  const uint32_t cbits[4] = {LvlxWord0(base, 0x82000E44u), LvlxWord0(base, 0x82023AD4u),
                             LvlxWord0(base, 0x82025208u), LvlxWord0(base, 0x82080E40u)};
  uint32_t step_bits = Load32(base, 0x8206FC18u);
  float step;
  std::memcpy(&step, &step_bits, 4);
  float fcol[4];
  for (int i = 0; i < 4; ++i)
    fcol[i] = float(double(float(double(float(double(int64_t(i)))) * double(step))));
  const float32x4_t vx = NrBits(ctx.v1.u32[3]);
  const float32x4_t vy = NrBits(ctx.v1.u32[2]);
  const float32x4_t c0 = LoadV(base, 0x820E6500u), c1 = LoadV(base, 0x820A8EB0u), c2 = LoadV(base, 0x820A8EC0u),
                    c3 = LoadV(base, 0x820A8F20u);
  const float32x4_t v120 = vmulq_f32(c0, s17);
  const float32x4_t v115 = NrFma(c0, s31, vy);
  const float32x4_t v122 = vaddq_f32(c1, vx);
  const float32x4_t v121 = vaddq_f32(c2, vy);
  const float32x4_t v117 = NrFma(c3, s17, vx);
  const float32x4_t v116 = NrFma(c3, s31, vy);
  const float32x4_t v114 = vaddq_f32(vx, v120);
  if (count <= 0) return;
  const float32x4_t zero = vreinterpretq_f32_u32(vdupq_n_u32(0));
  const float32x4_t two = vdupq_n_f32(2.0f), three = vdupq_n_f32(3.0f), four = vdupq_n_f32(4.0f),
                    five = vdupq_n_f32(5.0f), six = vdupq_n_f32(6.0f), seven = vdupq_n_f32(7.0f);
  for (int32_t k = 0; k < count; ++k) {
    const uint32_t e = entries + (uint32_t(Load16(base, keys + 2u * uint32_t(k))) << 6);
    const float32x4_t e0 = LoadV(base, e), e1 = LoadV(base, e + 16), e2 = LoadV(base, e + 32),
                      e3 = LoadV(base, e + 48);
    const float32x4_t v4 = vsubq_f32(zero, e2);
    const float32x4_t v30 = vsubq_f32(zero, e1);
    const float32x4_t v38 = vmulq_f32(e1, s31);
    const float32x4_t v27 = vbslq_f32(NrGt(zero, e2), s17, zero);
    const float32x4_t v26 = vbslq_f32(NrGt(zero, e1), zero, s31);
    const float32x4_t v127 = NrNmsub(v121, vdupq_laneq_f32(e1, 0), vmulq_f32(vdupq_laneq_f32(e2, 0), v122));
    const float32x4_t v126 = NrNmsub(v121, vdupq_laneq_f32(e1, 1), vmulq_f32(vdupq_laneq_f32(e2, 1), v122));
    const float32x4_t v125 = NrNmsub(v121, vdupq_laneq_f32(e1, 2), vmulq_f32(vdupq_laneq_f32(e2, 2), v122));
    const float32x4_t v124 = NrNmsub(v121, vdupq_laneq_f32(e1, 3), vmulq_f32(vdupq_laneq_f32(e2, 3), v122));
    const float32x4_t px = NrFma(v120, vdupq_laneq_f32(v4, 0), vdupq_laneq_f32(e0, 0));
    const float32x4_t py = NrFma(v120, vdupq_laneq_f32(v4, 1), vdupq_laneq_f32(e0, 1));
    const float32x4_t pz = NrFma(v120, vdupq_laneq_f32(v4, 2), vdupq_laneq_f32(e0, 2));
    const float32x4_t v12 = NrFma(vy, e1, vmulq_f32(vx, v4));
    float32x4_t q1 = NrFma(v30, v26, vmulq_f32(e2, v27));
    q1 = vsubq_f32(q1, v12);
    const float32x4_t q0 = vsubq_f32(q1, v38);
    const float32x4_t v13 = vsubq_f32(zero, v38);
    const float32x4_t q2 = NrFma(v13, two, q1);
    const float32x4_t q3 = NrFma(v13, three, q1);
    const uint32x4_t lanes =
        vandq_u32(NrGt(v117, vdupq_laneq_f32(e3, 0)), NrGt(vdupq_laneq_f32(e3, 1), v114));
    const uint32x4_t slabs =
        vandq_u32(NrGt(v116, vdupq_laneq_f32(e3, 2)), NrGt(vdupq_laneq_f32(e3, 3), v115));
    uint32_t hits[16];
    vst1q_u32(hits, vandq_u32(vandq_u32(NrCell(q1, px, py, pz), lanes), vdupq_laneq_u32(slabs, 0)));
    vst1q_u32(hits + 4, vandq_u32(vandq_u32(NrCell(q0, px, py, pz), lanes), vdupq_laneq_u32(slabs, 1)));
    vst1q_u32(hits + 8, vandq_u32(vandq_u32(NrCell(q2, px, py, pz), lanes), vdupq_laneq_u32(slabs, 2)));
    vst1q_u32(hits + 12, vandq_u32(vandq_u32(NrCell(q3, px, py, pz), lanes), vdupq_laneq_u32(slabs, 3)));
    const float32x4_t neg = vsubq_f32(zero, e1);
    const float32x4x4_t steps = {{vdupq_laneq_f32(neg, 0), vdupq_laneq_f32(neg, 1), vdupq_laneq_f32(neg, 2),
                                  vdupq_laneq_f32(neg, 3)}};
    for (uint32_t j = 0; j < 16; ++j) {
      if (!hits[j]) continue;
      const float32x4_t r0 =
          NrNmsub(e2, NrBits(cbits[j & 3]), NrFma(e1, vdupq_n_f32(fcol[j >> 2]), e0));
      const float32x4_t rows[8] = {r0,
                                   vaddq_f32(r0, v4),
                                   NrFma(v4, two, r0),
                                   NrFma(v4, three, r0),
                                   NrFma(v4, four, r0),
                                   NrFma(v4, five, r0),
                                   NrFma(v4, six, r0),
                                   NrFma(v4, seven, r0)};
      const uint32_t cell = (grid & ~15u) + 3072u * (j >> 2) + 128u * (j & 3);
      NrVolumeRows(base, cell, rows, v127, v126, v125, v124, steps);
      NrVolumeRows(base, cell + 64, rows + 4, v127, v126, v125, v124, steps);
    }
  }
}

#endif

}  // namespace

namespace {

bool SameStack(const PPCContext& a, const PPCContext& b) { return a.r1.u64 == b.r1.u64; }

}  // namespace

REX_HOOK_RAW(sub_8315B8D0) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_volume))) {
    if (CheckNow()) [[unlikely]] {
      Differential(g_volume, ctx, base, __imp__sub_8315B8D0,
                   {{ctx.r6.u32 & ~15u, 12288}, {0x83CC0520u, 36}, {ctx.r1.u32 + 36, 4}}, SameStack,
                   Native8315B8D0);
      return;
    }
    Native8315B8D0(ctx, base);
    return;
  }
#endif
  __imp__sub_8315B8D0(ctx, base);
}

namespace {

#if defined(__aarch64__)

inline uint32x4_t QuatLoad(uint8_t* base, uint32_t a) {
  return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(Host(base, a & ~15u))));
}

inline uint32x4_t QuatAt(const uint8_t* p, uint32_t off) {
  return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(p + off)));
}

inline float32x4_t QuatF(uint32x4_t v) { return vreinterpretq_f32_u32(v); }

inline uint32x4_t QuatU(float32x4_t v) { return vreinterpretq_u32_f32(v); }

inline uint32x4_t QuatMulAdd(uint32x4_t a, uint32x4_t b, uint32x4_t c) {
  return QuatU(NrFma(QuatF(a), QuatF(b), QuatF(c)));
}

inline uint32x4_t QuatRev(uint32x4_t v) {
  const uint32x4_t r = vrev64q_u32(v);
  return vextq_u32(r, r, 2);
}

inline uint32x4_t QuatDot(uint32x4_t a, uint32x4_t b) {
  const float32x4_t p = vmulq_f32(QuatF(a), QuatF(b));
  const float32x2_t s = vpadd_f32(vrev64_f32(vget_high_f32(p)), vrev64_f32(vget_low_f32(p)));
  return QuatU(vdupq_n_f32(vpadds_f32(s)));
}

inline uint32x4_t QuatRlimi11(uint32x4_t d, uint32x4_t b) { return vcopyq_laneq_u32(b, 1, d, 1); }

inline uint32x4_t QuatRlimi1(uint32x4_t d, uint32x4_t b) { return vcopyq_laneq_u32(d, 3, b, 3); }

inline uint32x4_t QuatRlimi13(uint32x4_t d, uint32x4_t b) { return vcopyq_laneq_u32(b, 2, d, 2); }

inline uint32x4_t QuatRlimi7(uint32x4_t d, uint32x4_t b) { return vcopyq_laneq_u32(b, 0, d, 0); }

inline uint64_t QuatSpan(uint32_t n, uint32_t knots) { return uint64_t(n >> 2) * (96u + 144u * uint64_t(knots - 1)); }

inline bool QuatRunnable(uint8_t* base, const PPCContext& ctx) {
  const uint32_t curves = ctx.r4.u32;
  const uint32_t n = Load32(base, curves + 4), knots = Load32(base, curves + 8);
  if (knots == 0) return false;
  const uint64_t span = QuatSpan(n, knots);
  return span <= (64u << 20) && Flat((curves + 16 + n * 4) & ~15u, uint32_t(span));
}

void Quat83420D18(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t out = ctx.r3.u32, curves = ctx.r4.u32, src = ctx.r5.u32;
  const uint32_t n = Load32(base, curves + 4), knots = Load32(base, curves + 8);
  const uint32_t values = Load32(base, src), table = Load32(base, src + 4);
  const uint32_t groups = n >> 2, segments = knots - 1;
  uint32_t keys = curves + 16;
  const uint8_t* d = Host(base, (curves + 16 + n * 4) & ~15u);
  const uint32x4_t sign = vdupq_n_u32(0x80000000u);
  uint32x4_t v63 = vdupq_n_u32(0);
  uint32x4_t v9 = v63, v8 = v63, v7 = v63;
  uint32x4_t v60 = QuatU(vdupq_n_f32(1.0f));
  if (groups) {
    const uint32x4_t v0 = vdupq_n_u32(1), v59 = vdupq_n_u32(0xFFFFFFFFu), v62 = vdupq_n_u32(2),
                     v55 = vdupq_n_u32(3), v19 = sign, v20 = v60;
    const uint32x4_t v61 = QuatU(vdupq_n_f32(0.5f));
    const uint32x4_t v21 = QuatLoad(base, 0x82001540u), v22 = QuatLoad(base, 0x82001530u),
                     v23 = QuatLoad(base, 0x82001510u), v57 = QuatLoad(base, 0x820014D0u),
                     v58 = QuatLoad(base, 0x820014B0u), v24 = QuatLoad(base, 0x82001520u),
                     v25 = QuatLoad(base, 0x820014F0u), v26 = QuatLoad(base, 0x82001500u),
                     v56 = QuatLoad(base, 0x820014E0u);
    uint32x4_t v1, v2, v3, v4, v5, v6, v10, v11, v12, v13, v15, v16, v17, v18, v27, v28, v29, v30, v31, v32, v33,
        v34, v35, v36, v37, v38, v39, v40, v41, v42, v43, v44, v45, v46, v47, v48, v49, v50, v51, v52, v53, v54;
    for (uint32_t g = 0; g < groups; ++g, keys += 16) {
      uint32_t e[4];
      for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t at = Load16(base, table + 2u * Load16(base, keys + 4 * i)) + Load16(base, keys + 4 * i + 2);
        e[i] = LvlxWord0(base, values + at);
      }
      const uint32x4_t raw = vld1q_u32(e);
      const uint32x4_t t = vbicq_u32(raw, vceqq_u32(raw, v59));
      v53 = QuatMulAdd(QuatAt(d, 0), t, QuatAt(d, 48));
      v52 = QuatMulAdd(QuatAt(d, 16), t, QuatAt(d, 64));
      v54 = QuatMulAdd(QuatAt(d, 32), t, QuatAt(d, 80));
      d += 96;
      for (uint32_t k = 0; k < segments; ++k, d += 144) {
        const uint32x4_t nx = QuatMulAdd(QuatAt(d, 48), t, QuatAt(d, 96));
        const uint32x4_t ny = QuatMulAdd(QuatAt(d, 64), t, QuatAt(d, 112));
        const uint32x4_t nz = QuatMulAdd(QuatAt(d, 80), t, QuatAt(d, 128));
        v53 = vbslq_u32(vcgtq_f32(QuatF(t), QuatF(QuatAt(d, 0))), nx, v53);
        v52 = vbslq_u32(vcgtq_f32(QuatF(t), QuatF(QuatAt(d, 16))), ny, v52);
        v54 = vbslq_u32(vcgtq_f32(QuatF(t), QuatF(QuatAt(d, 32))), nz, v54);
      }
      v29 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v61), vreinterpretq_f32_u32(v53)));
      v11 = vshlq_u32(v59, vreinterpretq_s32_u32(vandq_u32(v59, vdupq_n_u32(31))));
      v13 = v61;
      v28 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v61), vreinterpretq_f32_u32(v52)));
      v6 = v61;
      v27 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v61), vreinterpretq_f32_u32(v54)));
      v10 = vshlq_u32(v59, vreinterpretq_s32_u32(vandq_u32(v59, vdupq_n_u32(31))));
      v4 = v57;
      v2 = v56;
      v1 = v61;
      v31 = v57;
      v30 = v56;
      v3 = v57;
      v39 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v29), vreinterpretq_f32_u32(v58)));
      v38 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v28), vreinterpretq_f32_u32(v58)));
      v37 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v27), vreinterpretq_f32_u32(v58)));
      v12 = v39;
      v5 = v38;
      v18 = vbslq_u32(v11, v12, v13);
      v13 = vbslq_u32(v10, v5, v6);
      v36 = vreinterpretq_u32_f32(vaddq_f32(vreinterpretq_f32_u32(v39), vreinterpretq_f32_u32(v18)));
      v35 = vreinterpretq_u32_f32(vaddq_f32(vreinterpretq_f32_u32(v38), vreinterpretq_f32_u32(v13)));
      v34 = vreinterpretq_u32_s32(vcvtq_s32_f32(vreinterpretq_f32_u32(v36)));
      v33 = vreinterpretq_u32_s32(vcvtq_s32_f32(vreinterpretq_f32_u32(v35)));
      v5 = vreinterpretq_u32_f32(vcvtq_f32_s32(vreinterpretq_s32_u32(v34)));
      v13 = vandq_u32(v34, v55);
      v6 = vandq_u32(v33, v55);
      v32 = vreinterpretq_u32_f32(vcvtq_f32_s32(vreinterpretq_s32_u32(v33)));
      v12 = vaddq_u32(v0, v13);
      v54 = vandq_u32(v13, v0);
      v53 = vandq_u32(v13, v62);
      v16 = vaddq_u32(v0, v6);
      v51 = vandq_u32(v12, v0);
      v50 = vandq_u32(v12, v62);
      v18 = vceqq_u32(v54, v63);
      v52 = v16;
      v12 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v4), vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v29)));
      v29 = vceqq_u32(v51, v63);
      v17 = vceqq_u32(v53, v63);
      v16 = vceqq_u32(v50, v63);
      v49 = vandq_u32(v6, v0);
      v48 = vandq_u32(v6, v62);
      v41 = vandq_u32(v52, v0);
      v40 = vandq_u32(v52, v62);
      v12 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v12)));
      v13 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v12), vreinterpretq_f32_u32(v12)));
      v5 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v26), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v25)));
      v4 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v24), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v23)));
      v2 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v12)));
      v5 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v22)));
      v4 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v4), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v21)));
      v13 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v20)));
      v12 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v4), vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v12)));
      v47 = v13;
      v46 = v12;
      v2 = vbslq_u32(v18, v12, v13);
      v12 = v37;
      v5 = v47;
      v4 = v46;
      v13 = vbslq_u32(v29, v4, v5);
      v29 = vceqq_u32(v41, v63);
      v45 = v13;
      v13 = veorq_u32(v11, v2);
      v11 = veorq_u32(v11, v45);
      v5 = v45;
      v4 = vbslq_u32(v17, v2, v13);
      v13 = vbslq_u32(v16, v5, v11);
      v5 = vbslq_u32(v19, v12, v1);
      v11 = v32;
      v44 = v4;
      v43 = v13;
      v42 = vreinterpretq_u32_f32(vaddq_f32(vreinterpretq_f32_u32(v37), vreinterpretq_f32_u32(v5)));
      v13 = v32;
      v12 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v31), vreinterpretq_f32_u32(v11), vreinterpretq_f32_u32(v28)));
      v4 = v56;
      v28 = vceqq_u32(v49, v63);
      v31 = vceqq_u32(v48, v63);
      v1 = vceqq_u32(v40, v63);
      v39 = vreinterpretq_u32_s32(vcvtq_s32_f32(vreinterpretq_f32_u32(v42)));
      v11 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v30), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v12)));
      v13 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v11), vreinterpretq_f32_u32(v11)));
      v6 = vandq_u32(v39, v55);
      v5 = vreinterpretq_u32_f32(vcvtq_f32_s32(vreinterpretq_s32_u32(v39)));
      v15 = vaddq_u32(v0, v6);
      v38 = vandq_u32(v6, v0);
      v37 = vandq_u32(v6, v62);
      v36 = vandq_u32(v15, v0);
      v35 = vandq_u32(v15, v62);
      v30 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v26), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v25)));
      v27 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v3), vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v27)));
      v18 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v24), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v23)));
      v2 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v11)));
      v30 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v30), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v22)));
      v12 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v4), vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v27)));
      v3 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v18), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v21)));
      v5 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v30), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v20)));
      v13 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v12), vreinterpretq_f32_u32(v12)));
      v11 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v3), vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v11)));
      v18 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v26), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v25)));
      v27 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v24), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v23)));
      v4 = vbslq_u32(v29, v11, v5);
      v30 = vbslq_u32(v28, v11, v5);
      v2 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v12)));
      v34 = v4;
      v4 = veorq_u32(v10, v30);
      v10 = veorq_u32(v10, v34);
      v3 = vbslq_u32(v31, v30, v4);
      v11 = v34;
      v29 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v18), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v22)));
      v4 = vceqq_u32(v36, v63);
      v30 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v27), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v21)));
      v32 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v43), vreinterpretq_f32_u32(v3)));
      v5 = vbslq_u32(v1, v11, v10);
      v33 = v5;
      v5 = vceqq_u32(v38, v63);
      v1 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v44), vreinterpretq_f32_u32(v33)));
      v11 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v29), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v20)));
      v13 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v30), vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v12)));
      v54 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v43), vreinterpretq_f32_u32(v33)));
      v2 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v44), vreinterpretq_f32_u32(v3)));
      v3 = v9;
      v53 = v11;
      v52 = v13;
      v10 = v53;
      v11 = v52;
      v12 = v53;
      v6 = vbslq_u32(v4, v11, v10);
      v11 = vbslq_u32(v5, v13, v12);
      v4 = vceqq_u32(v35, v63);
      v5 = vceqq_u32(v37, v63);
      v13 = v6;
      v6 = veorq_u32(v19, v6);
      v51 = v11;
      v11 = v32;
      v4 = vbslq_u32(v4, v13, v6);
      v12 = v51;
      v10 = veorq_u32(v19, v51);
      v6 = v7;
      v50 = v4;
      v13 = vbslq_u32(v5, v12, v10);
      v5 = v8;
      v10 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v1), vreinterpretq_f32_u32(v50)));
      v29 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v54), vreinterpretq_f32_u32(v50)));
      v28 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v32), vreinterpretq_f32_u32(v50)));
      v30 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v54), vreinterpretq_f32_u32(v13)));
      v10 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v11), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v10)));
      v12 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v29)));
      v11 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v1), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v28)));
      v13 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v4), vreinterpretq_f32_u32(v30)));
      v27 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v60), vreinterpretq_f32_u32(v10)));
      v29 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v60), vreinterpretq_f32_u32(v12)));
      v28 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v60), vreinterpretq_f32_u32(v11)));
      v2 = v11;
      v30 = vreinterpretq_u32_f32(vmulq_f32(vreinterpretq_f32_u32(v60), vreinterpretq_f32_u32(v13)));
      v4 = v13;
      v27 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v12), vreinterpretq_f32_u32(v9), vreinterpretq_f32_u32(v27)));
      v29 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v9), vreinterpretq_f32_u32(v10), vreinterpretq_f32_u32(v29)));
      v28 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v12), vreinterpretq_f32_u32(v8), vreinterpretq_f32_u32(v28)));
      v12 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v12), vreinterpretq_f32_u32(v7), vreinterpretq_f32_u32(v30)));
      v30 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v8), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v27)));
      v1 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v8), vreinterpretq_f32_u32(v2), vreinterpretq_f32_u32(v29)));
      v31 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v7), vreinterpretq_f32_u32(v10), vreinterpretq_f32_u32(v28)));
      v60 = v1;
      v12 = vreinterpretq_u32_f32(NrFma(vreinterpretq_f32_u32(v9), vreinterpretq_f32_u32(v11), vreinterpretq_f32_u32(v12)));
      v9 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v7), vreinterpretq_f32_u32(v11), vreinterpretq_f32_u32(v30)));
      v60 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v6), vreinterpretq_f32_u32(v13), vreinterpretq_f32_u32(v60)));
      v8 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v3), vreinterpretq_f32_u32(v4), vreinterpretq_f32_u32(v31)));
      v7 = vreinterpretq_u32_f32(NrFnms(vreinterpretq_f32_u32(v5), vreinterpretq_f32_u32(v10), vreinterpretq_f32_u32(v12)));
    }
  }
  const uint32x4_t m48 = vzip2q_u32(v8, v60), m49 = vzip2q_u32(v9, v7), m46 = vzip1q_u32(v8, v60),
                   m47 = vzip1q_u32(v9, v7);
  const uint32x4_t a45 = vzip2q_u32(m49, m48), a44 = vzip1q_u32(m49, m48), a43 = vzip2q_u32(m47, m46),
                   a42 = vzip1q_u32(m47, m46);
  const uint32x4_t n41 = QuatU(vsubq_f32(QuatF(v63), QuatF(a45)));
  const uint32x4_t n39 = QuatU(vsubq_f32(QuatF(v63), QuatF(a43)));
  const uint32x4_t s40 = vextq_u32(a44, a44, 2), p38 = vrev64q_u32(a44), r37 = QuatRev(a44);
  const uint32x4_t s36 = vextq_u32(a42, a42, 2), p35 = vrev64q_u32(a42), r34 = QuatRev(a42);
  const uint32x4_t d55 = QuatDot(QuatRlimi11(n41, a45), r37);
  const uint32x4_t d61 = QuatDot(QuatRlimi1(n41, a45), a44);
  const uint32x4_t d59 = QuatDot(QuatRlimi13(n41, a45), s40);
  const uint32x4_t d57 = QuatDot(QuatRlimi7(n41, a45), p38);
  const uint32x4_t d51 = QuatDot(QuatRlimi11(n39, a43), r34);
  const uint32x4_t d54 = QuatDot(QuatRlimi1(n39, a43), a42);
  const uint32x4_t d53 = QuatDot(QuatRlimi13(n39, a43), s36);
  const uint32x4_t d52 = QuatDot(QuatRlimi7(n39, a43), p35);
  const uint32x4_t b50 = vzip1q_u32(d59, d61), b49 = vzip1q_u32(d55, d57);
  const uint32x4_t b48 = vzip1q_u32(b49, b50);
  const uint32x4_t b47 = vzip1q_u32(d53, d54), b45 = vzip1q_u32(d51, d52);
  const uint32x4_t n46 = QuatU(vsubq_f32(QuatF(v63), QuatF(b48)));
  const uint32x4_t b44 = vzip1q_u32(b45, b47);
  const uint32x4_t s43 = vextq_u32(b44, b44, 2), p42 = vrev64q_u32(b44), r41 = QuatRev(b44);
  const uint32x4_t d34 = QuatDot(QuatRlimi11(n46, b48), r41);
  const uint32x4_t d37 = QuatDot(QuatRlimi1(n46, b48), b44);
  const uint32x4_t d36 = QuatDot(QuatRlimi13(n46, b48), s43);
  const uint32x4_t d35 = QuatDot(QuatRlimi7(n46, b48), p42);
  const uint32x4_t r = vzip1q_u32(vzip1q_u32(d34, d35), vzip1q_u32(d36, d37));
  vst1q_u8(Host(base, out & ~15u), vrev32q_u8(vreinterpretq_u8_u32(r)));
}

#endif

}  // namespace

REX_HOOK_RAW(sub_83420D18) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_quat)) && QuatRunnable(base, ctx)) {
    if (CheckNow()) [[unlikely]] {
      Differential(g_quat, ctx, base, __imp__sub_83420D18, {{ctx.r3.u32 & ~15u, 16}}, SameResult, Quat83420D18);
      return;
    }
    Quat83420D18(ctx, base);
    return;
  }
#endif
  __imp__sub_83420D18(ctx, base);
}

namespace {

#if defined(__aarch64__)

inline float32x4_t CullArg(const PPCVRegister& r) {
  const uint32x4_t v = vld1q_u32(r.u32);
  const uint32x4_t s = vrev64q_u32(v);
  return vreinterpretq_f32_u32(vextq_u32(s, s, 2));
}

constexpr int32_t kCullRows = 448;

inline float32x4_t CullMin(float32x4_t a, float32x4_t b) {
  const uint32x4_t n = vmvnq_u32(vandq_u32(vceqq_f32(a, a), vceqq_f32(b, b)));
  return vbslq_f32(n, vaddq_f32(a, b), vbslq_f32(vcltq_f32(a, b), a, b));
}

inline float32x4_t CullMax(float32x4_t a, float32x4_t b) {
  const uint32x4_t n = vmvnq_u32(vandq_u32(vceqq_f32(a, a), vceqq_f32(b, b)));
  return vbslq_f32(n, vaddq_f32(a, b), vbslq_f32(vcgtq_f32(a, b), a, b));
}

inline float32x4_t CullMadd(float32x4_t a, float32x4_t b, float32x4_t c) { return NrFma(a, b, c); }

inline float32x4_t CullNmsub(float32x4_t a, float32x4_t b, float32x4_t c) {
  return vreinterpretq_f32_u32(
      vreinterpretq_u32_f32(NrFnms(a, b, c)));
}

inline float32x4_t CullRcp(float32x4_t a) {
  return simde__m128_to_neon_f32(VrefpEst(simde__m128_from_neon_f32(a)));
}

inline float32x4_t CullPerm99(float32x4_t b) {
  const float32x4_t t = vextq_f32(b, b, 1);
  return vcopyq_laneq_f32(vcopyq_laneq_f32(t, 2, b, 0), 3, b, 3);
}

inline float32x4_t CullSel(float32x4_t a, float32x4_t b, uint32x4_t m) { return vbslq_f32(m, b, a); }

inline uint32x4_t CullAnd(uint32x4_t a, uint32x4_t b) { return vandq_u32(a, b); }


inline uint32_t CullAll(uint32x4_t m) { return vminvq_u32(m) >> 31; }

inline void CullStore16(uint8_t* base, uint32_t a, uint16_t v) {
  v = __builtin_bswap16(v);
  std::memcpy(Host(base, a), &v, 2);
}

inline void CullStoreU(uint8_t* base, uint32_t a, uint32x4_t v) {
  vst1q_u8(Host(base, a & ~15u), vrev32q_u8(vreinterpretq_u8_u32(v)));
}

inline uint32x4_t CullLoadU(uint8_t* base, uint32_t a) { return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(Host(base, a & ~15u)))); }

inline void CullStoreRow(uint8_t* p, float32x4_t v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v))); }

void Cull831665D8(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t s = ctx.r3.u32;
  const float32x4_t a = CullArg(ctx.v1), b = CullArg(ctx.v2), c = CullArg(ctx.v3);
  const float32x4_t zero = vreinterpretq_f32_u32(vdupq_n_u32(0));
  const float32x4_t one = vdupq_n_f32(1.0f);
  const float32x4_t v59a = CullMin(a, b);
  const float32x4_t v58a = vzip1q_f32(a, c);
  const float32x4_t v57a = CullMax(a, b);
  const float32x4_t v56a = vzip2q_f32(a, c);
  const float32x4_t v55a = vzip1q_f32(b, zero);
  const float32x4_t v54a = vzip2q_f32(b, zero);
  const float32x4_t v52 = LoadV(base, s + 224);
  const float32x4_t v51a = vzip1q_f32(v58a, v55a);
  const float32x4_t v9a = vzip1q_f32(v56a, v54a);
  const float32x4_t v50a = vzip2q_f32(v58a, v55a);
  const float32x4_t v49a = CullPerm99(v51a);
  const float32x4_t v48a = CullMin(v59a, c);
  const float32x4_t v13a = CullRcp(v9a);
  const float32x4_t v12a = vdupq_laneq_f32(v51a, 0);
  const float32x4_t v47a = CullPerm99(v50a);
  const float32x4_t v46a = CullMax(v57a, c);
  const float32x4_t v63a = vsubq_f32(v51a, v49a);
  const float32x4_t v62a = vsubq_f32(v50a, v47a);
  const float32x4_t v45a = vrndmq_f32(v48a);
  const float32x4_t v7a = CullNmsub(v9a, v13a, one);
  const float32x4_t v5a = vdupq_laneq_f32(v63a, 2);
  const float32x4_t v8a = vdupq_laneq_f32(v63a, 0);
  const float32x4_t v4a = vdupq_laneq_f32(v62a, 0);
  const float32x4_t v3a = vdupq_laneq_f32(v62a, 2);
  const float32x4_t v44a = vsubq_f32(zero, v5a);
  const float32x4_t v43a = vsubq_f32(zero, v8a);
  const float32x4_t v42a = vsubq_f32(v46a, v45a);
  const float32x4_t v11a = CullMadd(v13a, v7a, v13a);
  const float32x4_t v13b = vmulq_f32(v44a, v4a);
  const float32x4_t v61a = vdupq_laneq_f32(v42a, 1);
  const float32x4_t v59b = vdupq_laneq_f32(v42a, 0);
  const float32x4_t v57b = CullMax(v59b, v61a);
  const float32x4_t v10a = CullMadd(v8a, v3a, v13b);
  if (CullAll(vcgeq_f32(zero, v10a))) {
    ctx.r3.u64 = 0;
    return;
  }
  const float32x4_t v8b = CullNmsub(v9a, v11a, one);
  const uint32_t lt_a = CullAll(vcgeq_f32(v52, v57b));
  const float32x4_t v41 = v10a;
  const float32x4_t v8c = CullMadd(v11a, v8b, v11a);
  const float32x4_t v13c = CullRcp(v41);
  const float32x4_t v40 = v8c;
  const float32x4_t v2a = CullNmsub(v10a, v13c, one);
  const float32x4_t v39a = CullPerm99(v40);
  const float32x4_t v10b = CullNmsub(v41, v13c, one);
  const float32x4_t v1a = vdupq_laneq_f32(v40, 0);
  const float32x4_t v38a = vsubq_f32(v40, v39a);
  const float32x4_t v11b = CullMadd(v13c, v2a, v13c);
  const float32x4_t v13d = CullMadd(v13c, v10b, v13c);
  const float32x4_t v8d = vdupq_laneq_f32(v38a, 0);
  const float32x4_t v2b = vdupq_laneq_f32(v38a, 2);
  const float32x4_t v37a = vsubq_f32(zero, v8d);
  const float32x4_t v30 = vmulq_f32(v43a, v2b);
  const float32x4_t v31 = CullNmsub(v41, v11b, one);
  const float32x4_t v0b = CullNmsub(v41, v13d, one);
  const float32x4_t v10c = vmulq_f32(v37a, v3a);
  const float32x4_t v8e = CullMadd(v8d, v5a, v30);
  const float32x4_t v9b = CullMadd(v11b, v31, v11b);
  const float32x4_t v0c = CullMadd(v13d, v0b, v13d);
  const float32x4_t v11c = CullMadd(v4a, v2b, v10c);
  const float32x4_t v36a = vmulq_f32(v8e, v0c);
  const float32x4_t v0d = vdupq_laneq_f32(v50a, 0);
  const float32x4_t v35a = vmulq_f32(v11c, v9b);
  const float32x4_t v34a = vsubq_f32(zero, v36a);
  const float32x4_t v33a = vsubq_f32(zero, v35a);
  const float32x4_t v10d = CullNmsub(v33a, v12a, v1a);
  const float32x4_t v12b = CullNmsub(v34a, v0d, v10d);
  const float32x4_t v32a = vzip1q_f32(v33a, v12b);
  const float32x4_t v58b = vzip1q_f32(v32a, v34a);
  const float32x4_t v0e = vmulq_f32(v62a, v51a);
  const float32x4_t v55b = vdupq_laneq_f32(v58b, 0);
  const float32x4_t v54b = vdupq_laneq_f32(v58b, 1);
  const float32x4_t v53b = vdupq_laneq_f32(v58b, 2);
  const float32x4_t v61b = vzip1q_f32(v45a, v46a);
  const float32x4_t v51b = vsubq_f32(zero, v55b);
  const float32x4_t v0f = CullNmsub(v63a, v50a, v0e);
  const float32x4_t v63b = vcopyq_laneq_f32(v63a, 3, v54b, 0);
  const float32x4_t v62b = vcopyq_laneq_f32(v62a, 3, v51b, 0);
  const float32x4_t v0g = vcopyq_laneq_f32(v0f, 3, v53b, 0);
  const uint32x4_t v7m = vcgeq_f32(v52, v57b);
  const uint32x4_t v8m = vcgtq_f32(zero, v62b);
  const float32x4_t v45b = vsubq_f32(zero, v62b);
  const float32x4_t v47b = vdupq_laneq_f32(v61b, 3);
  const float32x4_t v13e = LoadV(base, s + 11056);
  const float32x4_t v46b = vdupq_laneq_f32(v61b, 2);
  const float32x4_t v6a = vdupq_laneq_f32(v0g, 1);
  const float32x4_t v12c = LoadV(base, 0x820A8FB0u);
  const float32x4_t v9c = LoadV(base, 0x820A8FA0u);
  const float32x4_t v11d = LoadV(base, s + 11008);
  const float32x4_t v49b = vdupq_laneq_f32(v61b, 1);
  const float32x4_t v43b = LoadV(base, s + 11088);
  const float32x4_t v48b = vdupq_laneq_f32(v61b, 0);
  const float32x4_t v3b = CullSel(v9c, v12c, v7m);
  const float32x4_t v7b = vdupq_laneq_f32(v0g, 0);
  const float32x4_t v9d = CullSel(zero, v11d, v8m);
  const uint32x4_t v8n = vcgtq_f32(zero, v63b);
  const float32x4_t v4b = vdupq_laneq_f32(v45b, 0);
  const float32x4_t v35b = LoadV(base, s + 11024);
  const float32x4_t v40b = LoadV(base, s + 11072);
  const float32x4_t v5b = vdupq_laneq_f32(v45b, 1);
  const float32x4_t v0h = vdupq_laneq_f32(v0g, 2);
  const uint32x4_t v38m = vcgtq_f32(v47b, v43b);
  const float32x4_t v10e = vmulq_f32(v62b, v9d);
  const float32x4_t v9e = vsubq_f32(zero, v63b);
  const float32x4_t v4c = CullMadd(v4b, v13e, v7b);
  const float32x4_t v7c = vdupq_laneq_f32(v45b, 2);
  const uint32x4_t v37m = vcgtq_f32(v40b, v46b);
  const float32x4_t v44b = LoadV(base, s + 11040);
  const uint32x4_t v42m = vcgtq_f32(v49b, v13e);
  const float32x4_t v6b = CullMadd(v5b, v13e, v6a);
  const float32x4_t v13f = CullMadd(v7c, v13e, v0h);
  const uint32x4_t v39m = vcgtq_f32(v44b, v48b);
  const float32x4_t v0i = CullSel(v35b, zero, v8n);
  const float32x4_t v34b = vmulq_f32(v63b, v35b);
  const uint32x4_t v36m = vcgtq_f32(v41, zero);
  const float32x4_t v0j = CullMadd(v9e, v0i, v10e);
  const uint32x4_t v32m = CullAnd(v37m, v38m);
  const uint32x4_t v33m = CullAnd(v39m, v42m);
  const uint32x4_t v63m = vdupq_laneq_u32(v32m, 0);
  const uint32x4_t v62m = vdupq_laneq_u32(v32m, 1);
  const uint32x4_t v59m = vdupq_laneq_u32(v32m, 2);
  const uint32x4_t v61m = CullAnd(vreinterpretq_u32_f32(v3b), v36m);
  const uint32x4_t v58m = CullAnd(v33m, v63m);
  const uint32x4_t v57m = CullAnd(v33m, v62m);
  const uint32x4_t v56m = CullAnd(v33m, v59m);
  const float32x4_t v55c = vsubq_f32(v0j, v34b);
  const float32x4_t v48c = vsubq_f32(v55c, v34b);
  const float32x4_t v54c = vdupq_laneq_f32(v0j, 1);
  const float32x4_t v53c = vdupq_laneq_f32(v0j, 0);
  const float32x4_t v47c = vdupq_laneq_f32(v55c, 1);
  const float32x4_t v46c = vdupq_laneq_f32(v55c, 0);
  const float32x4_t v52c = vdupq_laneq_f32(v0j, 2);
  const uint32x4_t v51m = vcgtq_f32(v6b, v54c);
  const uint32x4_t v50m = vcgtq_f32(v4c, v53c);
  const float32x4_t v45c = vdupq_laneq_f32(v55c, 2);
  const uint32x4_t v44m = vcgtq_f32(v6b, v47c);
  const uint32x4_t v43m = vcgtq_f32(v4c, v46c);
  const uint32x4_t v49m = vcgtq_f32(v13f, v52c);
  const uint32x4_t v41m = vcgtq_f32(v13f, v45c);
  const float32x4_t v39c = vdupq_laneq_f32(v48c, 1);
  const float32x4_t v38c = vdupq_laneq_f32(v48c, 0);
  const float32x4_t v36c = vdupq_laneq_f32(v48c, 2);
  const uint32x4_t v35m = vcgtq_f32(v6b, v39c);
  const uint32x4_t v34m = vcgtq_f32(v4c, v38c);
  const uint32x4_t v42n = CullAnd(v50m, v51m);
  const uint32x4_t v32n = vcgtq_f32(v13f, v36c);
  const uint32x4_t v33n = CullAnd(v43m, v44m);
  const uint32x4_t v40m = CullAnd(v42n, v49m);
  const uint32x4_t v63n = CullAnd(v33n, v41m);
  const uint32x4_t v37n = CullAnd(v40m, v58m);
  const uint32x4_t v62n = CullAnd(v63n, v57m);
  const uint32x4_t v59n = CullAnd(v34m, v35m);
  const uint32x4_t v0m = CullAnd(v37n, v61m);
  const uint32x4_t v13m = CullAnd(v62n, v61m);
  const uint32x4_t v58n = CullAnd(v59n, v32n);
  const uint32x4_t v57n = vorrq_u32(v0m, v13m);
  const uint32x4_t v56n = CullAnd(v58n, v56m);
  const uint32x4_t v12m = CullAnd(v56n, v61m);
  const uint32x4_t v55m = vorrq_u32(v57n, v12m);
  const uint32_t lt_c = CullAll(vceqq_u32(v55m, vdupq_n_u32(0)));
  ctx.r3.u64 = lt_c ? 0 : 1;
  if (lt_c) return;
  const uint32_t sum = ctx.r5.u32 + ctx.r6.u32;
  if (int32_t(sum) >= kCullRows) return;
  uint8_t* row = Host(base, (ctx.r5.u32 << 6) + ctx.r4.u32);
  CullStoreRow(row, v0g);
  CullStoreRow(row + 16, v63b);
  CullStoreRow(row + 32, v62b);
  CullStoreRow(row + 48, v61b);
  const uint16_t value = uint16_t(sum);
  const uint32_t counters = s + 48 * lt_a;
  for (uint32_t i = 0; i < 12; ++i)
    CullStore16(base, s + ((Load32(base, counters + 4 * i) + 122 + 448 * i) << 1), value);
  const uint32x4_t c0 = CullLoadU(base, counters), c1 = CullLoadU(base, counters + 16),
                   c2 = CullLoadU(base, counters + 32);
  CullStoreU(base, counters, vreinterpretq_u32_s32(vqaddq_s32(vreinterpretq_s32_u32(c0), vreinterpretq_s32_u32(v0m))));
  CullStoreU(base, counters + 32,
             vreinterpretq_u32_s32(vqaddq_s32(vreinterpretq_s32_u32(c2), vreinterpretq_s32_u32(v12m))));
  CullStoreU(base, counters + 16,
             vreinterpretq_u32_s32(vqaddq_s32(vreinterpretq_s32_u32(c1), vreinterpretq_s32_u32(v13m))));
}

#endif

#if defined(__aarch64__)

bool CullCheckable(const PPCContext& ctx, uint8_t* base) {
  const uint32_t lo = ctx.r3.u32 & ~15u;
  if (!Flat(lo, 11120)) return false;
  for (uint32_t blk = 0; blk < 2; ++blk)
    for (uint32_t i = 0; i < 12; ++i) {
      const uint32_t at = ctx.r3.u32 + ((Load32(base, ctx.r3.u32 + 48 * blk + 4 * i) + 122 + 448 * i) << 1);
      if (at - lo > 11118) return false;
    }
  return true;
}

bool CullSameRegs(const PPCContext& a, const PPCContext& b) { return a.r3.u64 == b.r3.u64 && a.r1.u64 == b.r1.u64; }

#endif

}  // namespace

REX_HOOK_RAW(sub_831665D8) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_cull)) && !(ctx.r1.u32 & 15) && Flat((ctx.r5.u32 << 6) + ctx.r4.u32, 64)) {
    if (CheckNow()) [[unlikely]] {
      if (CullCheckable(ctx, base)) {
        std::vector<Region> regions{{ctx.r3.u32 & ~15u, 11120}};
        if (ctx.r5.s32 + ctx.r6.s32 < kCullRows) regions.push_back({(ctx.r5.u32 << 6) + ctx.r4.u32, 64});
        Differential(g_cull, ctx, base, __imp__sub_831665D8, regions, CullSameRegs, Cull831665D8);
        return;
      }
      __imp__sub_831665D8(ctx, base);
      return;
    }
    Cull831665D8(ctx, base);
    return;
  }
#endif
  __imp__sub_831665D8(ctx, base);
}

namespace {

#if defined(__aarch64__)

constexpr uint32_t kBlendThreshold = 0x820CAE18u;
constexpr uint32_t kBlendMaxGroups = 1u << 20;

struct BlendCounts {
  uint32_t vecs;
  uint32_t quats;
  uint32_t floats;
};

inline uint32_t BlendGroups(uint8_t* base, uint32_t a) { return uint32_t(int32_t(Load32(base, a) + 3) >> 2); }

inline BlendCounts BlendCount(const PPCContext& ctx, uint8_t* base) {
  const uint32_t s = ctx.r3.u32;
  return {BlendGroups(base, s + 16), BlendGroups(base, s + 20), BlendGroups(base, s + 24)};
}

inline bool BlendRunnable(const PPCContext& ctx, uint8_t* base, const BlendCounts& n) {
  if (n.vecs > kBlendMaxGroups || n.quats > kBlendMaxGroups || n.floats > kBlendMaxGroups) return false;
  const uint32_t s = ctx.r3.u32;
  const uint32_t a = Load32(base, s), b = Load32(base, s + 4), w = Load32(base, s + 8);
  const uint32_t data = 64u * (n.vecs + n.quats) + 16u * n.floats, weights = 16u * (n.vecs + n.quats + n.floats);
  return Flat(a & ~15u, data) && Flat(b & ~15u, data) && Flat((w ? w : b) & ~15u, weights);
}

inline float32x4_t BlendLoad(const uint8_t* p) { return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(p))); }

inline void BlendStore(uint8_t* p, float32x4_t v) { vst1q_u8(p, vrev32q_u8(vreinterpretq_u8_f32(v))); }

inline uint32x4_t BlendBits(float32x4_t v) { return vreinterpretq_u32_f32(v); }

inline float32x4_t BlendFloat(uint32x4_t v) { return vreinterpretq_f32_u32(v); }

inline uint32x4_t BlendInvalid(float32x4_t v) { return vceqq_u32(BlendBits(v), vdupq_n_u32(0xFFFFFFFFu)); }

inline float32x4_t BlendSel(float32x4_t a, float32x4_t b, uint32x4_t m) { return vbslq_f32(m, b, a); }

inline float32x4_t BlendOr(uint32x4_t m, float32x4_t v) { return BlendFloat(vorrq_u32(m, BlendBits(v))); }

inline float32x4_t BlendSums(float32x4_t p0, float32x4_t p1, float32x4_t p2, float32x4_t p3) {
  const float64x2_t l01 = vreinterpretq_f64_f32(vtrn1q_f32(p0, p1)), h01 = vreinterpretq_f64_f32(vtrn2q_f32(p0, p1));
  const float64x2_t l23 = vreinterpretq_f64_f32(vtrn1q_f32(p2, p3)), h23 = vreinterpretq_f64_f32(vtrn2q_f32(p2, p3));
  const float32x4_t c0 = vreinterpretq_f32_f64(vtrn1q_f64(l01, l23)), c1 = vreinterpretq_f32_f64(vtrn1q_f64(h01, h23));
  const float32x4_t c2 = vreinterpretq_f32_f64(vtrn2q_f64(l01, l23)), c3 = vreinterpretq_f32_f64(vtrn2q_f64(h01, h23));
  return vaddq_f32(vaddq_f32(c3, c2), vaddq_f32(c1, c0));
}

struct BlendState {
  float32x4_t t;
  float32x4_t zero;
  float32x4_t one;
  float32x4_t low;
  float32x4_t high;
  uint32x4_t fixed;
  uint32x4_t unweighted;
};

inline float32x4_t BlendWeight(const BlendState& s, const uint8_t* w) {
  return BlendSel(vminq_f32(vmaxq_f32(vmulq_f32(s.t, BlendLoad(w)), s.zero), s.one), s.t, s.unweighted);
}

inline float32x4_t BlendPick(float32x4_t r, float32x4_t a, float32x4_t b, uint32x4_t keep_a, uint32x4_t keep_b) {
  return BlendSel(BlendSel(r, BlendOr(keep_a, a), BlendInvalid(b)), BlendOr(keep_b, b), BlendInvalid(a));
}

template <int I>
inline float32x4_t BlendVec(float32x4_t a, float32x4_t b, float32x4_t w, uint32x4_t keep_a, uint32x4_t keep_b) {
  const float32x4_t r = MulAdd(vsubq_f32(b, a), vdupq_laneq_f32(w, I), a);
  return BlendPick(r, a, b, vdupq_laneq_u32(keep_a, I), vdupq_laneq_u32(keep_b, I));
}

template <int I>
inline float32x4_t BlendNear(const BlendState& s, float32x4_t a, float32x4_t b, float32x4_t w, uint32x4_t flip) {
  const float32x4_t near = BlendSel(a, vsubq_f32(s.zero, a), vdupq_laneq_u32(flip, I));
  return MulAdd(vsubq_f32(b, near), vdupq_laneq_f32(w, I), near);
}

template <int I>
inline float32x4_t BlendNorm(float32x4_t q, float32x4_t a, float32x4_t b, float32x4_t f, uint32x4_t keep_a,
                             uint32x4_t keep_b) {
  return BlendPick(vmulq_f32(q, vdupq_laneq_f32(f, I)), a, b, vdupq_laneq_u32(keep_a, I), vdupq_laneq_u32(keep_b, I));
}

void Blend83441C48(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t st = ctx.r3.u32;
  const BlendCounts n = BlendCount(ctx, base);
  const uint32_t w_at = Load32(base, st + 8), b_at = Load32(base, st + 4);
  uint8_t* a = Host(base, Load32(base, st) & ~15u);
  const uint8_t* b = Host(base, b_at & ~15u);
  const uint8_t* w = Host(base, (w_at ? w_at : b_at) & ~15u);
  const uint32_t t_bits = Load32(base, st + 12);
  float t_in;
  std::memcpy(&t_in, &t_bits, 4);
  const float t = float(double(t_in));
  BlendState s;
  s.unweighted = vdupq_n_u32(w_at == 0 ? 0xFFFFFFFFu : 0u);
  s.t = vdupq_n_f32(t);
  s.zero = BlendFloat(vdupq_n_u32(0));
  s.one = vdupq_n_f32(1.0f);
  s.low = BlendFloat(vdupq_n_u32(LvlxWord0(base, kBlendThreshold)));
  s.high = vsubq_f32(s.one, s.low);
  s.fixed = vdupq_n_u32(Host(base, st + 28)[0] == 0 ? 0xFFFFFFFFu : 0u);
  for (uint32_t g = 0; g < n.vecs; ++g, a += 64, b += 64, w += 16) {
    const float32x4_t wt = BlendWeight(s, w);
    const uint32x4_t keep_a = vandq_u32(s.fixed, vcgtq_f32(wt, s.high));
    const uint32x4_t keep_b = vcgtq_f32(s.low, wt);
    const float32x4_t a0 = BlendLoad(a), a1 = BlendLoad(a + 16), a2 = BlendLoad(a + 32), a3 = BlendLoad(a + 48);
    const float32x4_t b0 = BlendLoad(b), b1 = BlendLoad(b + 16), b2 = BlendLoad(b + 32), b3 = BlendLoad(b + 48);
    BlendStore(a, BlendVec<0>(a0, b0, wt, keep_a, keep_b));
    BlendStore(a + 16, BlendVec<1>(a1, b1, wt, keep_a, keep_b));
    BlendStore(a + 32, BlendVec<2>(a2, b2, wt, keep_a, keep_b));
    BlendStore(a + 48, BlendVec<3>(a3, b3, wt, keep_a, keep_b));
  }
  const float32x4_t half = vdupq_n_f32(0.5f);
  for (uint32_t g = 0; g < n.quats; ++g, a += 64, b += 64, w += 16) {
    const float32x4_t wt = BlendWeight(s, w);
    const uint32x4_t keep_a = vandq_u32(s.fixed, vcgtq_f32(wt, s.high));
    const uint32x4_t keep_b = vcgtq_f32(s.low, wt);
    const float32x4_t a0 = BlendLoad(a), a1 = BlendLoad(a + 16), a2 = BlendLoad(a + 32), a3 = BlendLoad(a + 48);
    const float32x4_t b0 = BlendLoad(b), b1 = BlendLoad(b + 16), b2 = BlendLoad(b + 32), b3 = BlendLoad(b + 48);
    const uint32x4_t flip =
        vcgtq_f32(s.zero, BlendSums(vmulq_f32(b0, a0), vmulq_f32(b1, a1), vmulq_f32(b2, a2), vmulq_f32(b3, a3)));
    const float32x4_t q0 = BlendNear<0>(s, a0, b0, wt, flip), q1 = BlendNear<1>(s, a1, b1, wt, flip);
    const float32x4_t q2 = BlendNear<2>(s, a2, b2, wt, flip), q3 = BlendNear<3>(s, a3, b3, wt, flip);
    const float32x4_t len = BlendSums(vmulq_f32(q0, q0), vmulq_f32(q1, q1), vmulq_f32(q2, q2), vmulq_f32(q3, q3));
    const float32x4_t r = simde__m128_to_neon_f32(VrsqrtefpEst(simde__m128_from_neon_f32(len)));
    const float32x4_t e = BlendFloat(
        BlendBits(NrFnms(half, vmulq_f32(len, vmulq_f32(r, r)), half)));
    const float32x4_t f = MulAdd(r, e, r);
    BlendStore(a, BlendNorm<0>(q0, a0, b0, f, keep_a, keep_b));
    BlendStore(a + 16, BlendNorm<1>(q1, a1, b1, f, keep_a, keep_b));
    BlendStore(a + 32, BlendNorm<2>(q2, a2, b2, f, keep_a, keep_b));
    BlendStore(a + 48, BlendNorm<3>(q3, a3, b3, f, keep_a, keep_b));
  }
  for (uint32_t g = 0; g < n.floats; ++g, a += 16, b += 16, w += 16) {
    const float32x4_t wt = BlendWeight(s, w);
    const float32x4_t va = BlendLoad(a), vb = BlendLoad(b);
    const float32x4_t r = MulAdd(vsubq_f32(vb, va), wt, va);
    BlendStore(a, BlendPick(r, va, vb, vandq_u32(s.fixed, vcgtq_f32(wt, s.high)), vcgtq_f32(s.low, wt)));
  }
  ctx.r3.u64 = 1;
}

bool BlendSameRegs(const PPCContext& a, const PPCContext& b) { return a.r3.u64 == b.r3.u64 && a.r1.u64 == b.r1.u64; }

#endif

}  // namespace

REX_HOOK_RAW(sub_83441C48) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_blend))) {
    const BlendCounts n = BlendCount(ctx, base);
    if (BlendRunnable(ctx, base, n)) {
      if (!CheckNow()) [[likely]] {
        Blend83441C48(ctx, base);
        return;
      }
      const uint32_t at = Load32(base, ctx.r3.u32) & ~15u;
      const uint64_t size = 64ull * (uint64_t(n.vecs) + n.quats) + 16ull * n.floats;
      if (size <= (1u << 20) && Flat(at, uint32_t(size))) {
        Differential(g_blend, ctx, base, __imp__sub_83441C48, {{at, uint32_t(size)}}, BlendSameRegs, Blend83441C48);
        return;
      }
    }
  }
#endif
  __imp__sub_83441C48(ctx, base);
}

namespace {

#if defined(__aarch64__)

inline void BoundStore32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(base, a), &v, 4);
}

bool BoundOverlap(uint8_t* base, uint32_t self, uint32_t box) {
  const float32x4_t lo = LoadV(base, box), hi = LoadV(base, box + 16), sphere = LoadV(base, self + 128);
  const float32x4_t half = vdupq_n_f32(0.5f);
  const float32x4_t center = vmulq_f32(vaddq_f32(hi, lo), half);
  const float32x4_t extent = vmulq_f32(vsubq_f32(hi, lo), half);
  const float32x4_t gap = vmaxq_f32(vdupq_n_f32(0.0f), vsubq_f32(vabsq_f32(vsubq_f32(sphere, center)), extent));
  const float dist = vaddvq_f32(vsetq_lane_f32(0.0f, vmulq_f32(gap, gap), 3));
  const float radius = vgetq_lane_f32(sphere, 3);
  return radius * radius >= dist;
}

void Bound83585DE8(PPCContext& ctx, uint8_t* base) {
  const uint32_t self = ctx.r3.u32, box = ctx.r4.u32;
  uint32_t flags = Load32(base, self + 268);
  bool hit = false;
  const uint64_t lr = ctx.lr;
  if (flags & 1) {
    const PPCRegister sp = ctx.r1;
    BoundStore32(base, sp.u32 - 8, uint32_t(lr));
    BoundStore32(base, sp.u32 - 24, 0);
    BoundStore32(base, sp.u32 - 20, 0);
    BoundStore32(base, sp.u32 - 16, 0);
    BoundStore32(base, sp.u32 - 12, 0);
    BoundStore32(base, sp.u32 - 112, sp.u32);
    ctx.r1.u32 = sp.u32 - 112;
    ctx.lr = 0x83585E1C;
    sub_826B9248(ctx, base);
    ctx.r1 = sp;
    hit = (ctx.r3.u32 & 0xFF) != 0;
    flags = Load32(base, self + 268);
  }
  if ((flags & 2) && !hit) {
    ctx.fpscr.enableFlushMode();
    hit = BoundOverlap(base, self, box);
  }
  ctx.lr = uint32_t(lr);
  ctx.r3.u64 = hit ? 0 : 1;
}

#endif

}  // namespace

void BoundOriginal(PPCContext& ctx, uint8_t* base) { __imp__sub_83585DE8(ctx, base); }

REX_HOOK_RAW(sub_83585DE8) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_bound))) {
    if (CheckNow() && !(Load32(base, ctx.r3.u32 + 268) & 1)) [[unlikely]] {
      Differential(g_bound, ctx, base, BoundOriginal, {}, SameResult, Bound83585DE8);
      return;
    }
    Bound83585DE8(ctx, base);
    return;
  }
#endif
  __imp__sub_83585DE8(ctx, base);
}

namespace {

#if defined(__aarch64__)

constexpr uint32_t kPackMaskTable = 0x83E2BBD0u;
constexpr uint32_t kPackConstA = 0x8206F5F4u;
constexpr uint32_t kPackConstB = 0x8206F5F0u;
constexpr uint32_t kPackDefaultBias = 0x82000E44u;
constexpr uint32_t kPackLengthFloor = 0x82001480u;

inline float PackBits(uint32_t bits) {
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}

inline uint32_t PackRound(uint32_t bits) {
  const double d = double(PackBits(bits));
  const float f = float(d);
  uint32_t out;
  std::memcpy(&out, &f, 4);
  return out;
}

inline uint32x4_t PackHalf(uint16x4_t h16) {
  const uint32x4_t h = vmovl_u16(h16);
  const uint32x4_t e = vandq_u32(h, vdupq_n_u32(0x7C00u));
  const uint32x4_t sign = vshlq_n_u32(vandq_u32(h, vdupq_n_u32(0x8000u)), 16);
  const uint32x4_t full = vorrq_u32(vorrq_u32(sign, vshlq_n_u32(vaddq_u32(e, vdupq_n_u32(0x1C000u)), 13)),
                                    vshlq_n_u32(vandq_u32(h, vdupq_n_u32(0x3FFu)), 13));
  return vbslq_u32(vceqq_u32(e, vdupq_n_u32(0)), sign, full);
}

inline uint16x8_t PackHalves(uint8_t* base, uint32_t a) {
  return vreinterpretq_u16_u8(vrev16q_u8(vld1q_u8(Host(base, a & ~15u))));
}

inline uint16x4_t PackLvlxHalves(uint8_t* base, uint32_t ea) {
  if ((ea & 15) <= 8) return vreinterpret_u16_u8(vrev16_u8(vld1_u8(Host(base, ea))));
  static const uint8_t kIota[16] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
  const uint8x16_t block = vld1q_u8(Host(base, ea & ~15u));
  const uint8x16_t shifted = vqtbl1q_u8(block, vaddq_u8(vld1q_u8(kIota), vdupq_n_u8(uint8_t(ea & 15))));
  return vget_low_u16(vreinterpretq_u16_u8(vrev16q_u8(shifted)));
}

inline float32x4_t PackRaw(uint8_t* base, uint32_t a) {
  return vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(Host(base, a & ~15u))));
}

struct PackLoop {
  uint32_t us, gs, qs, ps, rs, hs, ks;
  uint8x16x2_t table;
  float32x4_t vx, vy, vz, ca, cb, bias, near2, far2;
};

struct PackStep {
  uint32x4_t cull;
  float32x4_t dist;
};

__attribute__((always_inline)) inline PackStep PackEval(uint8_t* base, const PackLoop& l, uint32_t step) {
  const uint16x8_t h = PackHalves(base, l.hs + 16 * step);
  const uint16x4_t u = PackLvlxHalves(base, l.us + 8 * step);
  const float32x4_t p = PackRaw(base, l.ps + 16 * step);
  const uint16x4_t g = PackLvlxHalves(base, l.gs + 8 * step);
  const uint16x8_t k = PackHalves(base, l.ks + 16 * step);
  const float32x4_t q = PackRaw(base, l.qs + 16 * step);
  const float32x4_t r = PackRaw(base, l.rs + 16 * step);
  const float32x4_t x = vreinterpretq_f32_u32(PackHalf(vget_low_u16(vuzp1q_u16(h, h))));
  const float32x4_t y = vreinterpretq_f32_u32(PackHalf(vget_low_u16(vuzp2q_u16(h, h))));
  const float32x4_t z = vreinterpretq_f32_u32(PackHalf(vget_low_u16(vuzp1q_u16(k, k))));
  const float32x4_t dx = vsubq_f32(vaddq_f32(q, x), l.vx);
  const float32x4_t dy = vsubq_f32(vaddq_f32(p, y), l.vy);
  const float32x4_t dz = vsubq_f32(vaddq_f32(r, z), l.vz);
  const float32x4_t dist = NrFma(dz, dz, NrFma(dx, dx, vmulq_f32(dy, dy)));
  const float32x4_t uf = vcvtq_f32_u32(vmovl_u16(u));
  const uint32x4_t kind = vmovl_u16(vshr_n_u16(vand_u16(g, vdup_n_u16(0x70)), 4));
  const uint32x4_t pick = vmlaq_u32(vdupq_n_u32(0x03020100u), kind, vdupq_n_u32(0x04040404u));
  const float32x4_t scale = vreinterpretq_f32_u8(vqtbl2q_u8(l.table, vreinterpretq_u8_u32(pick)));
  const uint32x4_t special = vandq_u32(vceqq_u32(kind, vdupq_n_u32(5)), vcgeq_f32(l.ca, uf));
  const float32x4_t offset = vbslq_f32(special, l.cb, l.ca);
  const float32x4_t radius = vaddq_f32(NrFma(uf, scale, offset), l.bias);
  return {vorrq_u32(vcgtq_f32(dist, vmulq_f32(radius, radius)),
                    vorrq_u32(vcgtq_f32(dist, l.far2), vcgtq_f32(l.near2, dist))),
          dist};
}

inline float32x4_t PackLength(float32x4_t dist, float32x4_t floor) {
  const float32x4_t e = simde__m128_to_neon_f32(VrsqrtefpEst(simde__m128_from_neon_f32(dist)));
  const float32x4_t half = vdupq_n_f32(0.5f);
  const float32x4_t t = NrFnms(half, vmulq_f32(dist, vmulq_f32(e, e)), half);
  const float32x4_t r = NrFma(e, t, e);
  return vreinterpretq_f32_u32(vandq_u32(vcgeq_f32(dist, floor), vreinterpretq_u32_f32(vmulq_f32(dist, r))));
}

inline bool PackDisjoint(uint64_t a0, uint64_t a1, uint64_t b0, uint64_t b1) { return a1 <= b0 || b1 <= a0; }

inline bool PackApart(const PackLoop& l, uint32_t out, uint32_t n) {
  const uint64_t o0 = out & ~15u;
  const uint64_t o1 = o0 + (n > 128 ? uint64_t(((n - 1) >> 5) + 1) * 16 : 64);
  const uint64_t narrow = 8ull * n + 16, wide = 16ull * n + 16;
  const uint32_t small[2] = {l.us, l.gs};
  for (uint32_t a : small)
    if (!PackDisjoint(o0, o1, uint64_t(a & ~15u), uint64_t(a) + narrow)) return false;
  const uint32_t big[5] = {l.qs, l.ps, l.rs, l.hs, l.ks};
  for (uint32_t a : big)
    if (!PackDisjoint(o0, o1, uint64_t(a & ~15u), uint64_t(a) + wide)) return false;
  return PackDisjoint(o0, o1, kPackMaskTable, uint64_t(kPackMaskTable) + 512);
}

inline bool PackRunnable(const PPCContext& ctx, uint8_t* base) {
  if (ctx.r1.u32 & 15) return false;
  const uint32_t out = ctx.r3.u32 & ~15u, list = ctx.r5.u32;
  const int32_t n = int32_t(Load32(base, list + 4));
  const uint32_t size = n > 128 ? uint32_t(((n - 1) >> 5) + 1) * 16u : 64u;
  if (n > (1 << 24) || !Flat(out, size)) return false;
  return uint64_t(out) + size <= list || uint64_t(list) + 56 <= out;
}

inline uint32_t PackRegionSize(const PPCContext& ctx, uint8_t* base) {
  const int32_t n = int32_t(Load32(base, ctx.r5.u32 + 4));
  return n > 128 ? uint32_t(((n - 1) >> 5) + 1) * 16u : 64u;
}

inline bool PackLengthsRunnable(const PPCContext& ctx, uint8_t* base) {
  if (!PackRunnable(ctx, base)) return false;
  const uint32_t list = ctx.r5.u32;
  const int32_t n = int32_t(Load32(base, list + 4));
  if (n <= 0) return true;
  const uint64_t l0 = ctx.r6.u32 & ~15u, l1 = l0 + 16ull * uint32_t(n);
  if (!Flat(uint32_t(l0), uint32_t(l1 - l0))) return false;
  const uint64_t o0 = ctx.r3.u32 & ~15u, o1 = o0 + PackRegionSize(ctx, base);
  if (!PackDisjoint(l0, l1, o0, o1) || !PackDisjoint(l0, l1, list, uint64_t(list) + 56) ||
      !PackDisjoint(l0, l1, kPackMaskTable, uint64_t(kPackMaskTable) + 512) ||
      !PackDisjoint(l0, l1, kPackLengthFloor, uint64_t(kPackLengthFloor) + 16))
    return false;
  const uint64_t narrow = 8ull * uint32_t(n) + 16, wide = 16ull * uint32_t(n) + 16;
  for (uint32_t at : {20u, 24u}) {
    const uint32_t a = Load32(base, list + at);
    if (!PackDisjoint(l0, l1, a & ~15u, uint64_t(a) + narrow)) return false;
  }
  for (uint32_t at : {28u, 32u, 36u, 48u, 52u}) {
    const uint32_t a = Load32(base, list + at);
    if (!PackDisjoint(l0, l1, a & ~15u, uint64_t(a) + wide)) return false;
  }
  return true;
}

template <bool kLengths>
void PackRun(PPCContext& ctx, uint8_t* base) {
  const uint32_t out = ctx.r3.u32, holder = ctx.r4.u32, list = ctx.r5.u32, lengths = ctx.r6.u32;
  const bool own = (ctx.r7.u32 & 0xFF) != 0;
  const uint32_t obj = Load32(base, holder);
  const uint32_t fill = PackRound(Load32(base, obj + 9704));
  uint32x4_t lo, hi;
  if (own) {
    uint32_t w[8];
    for (uint32_t k = 0; k < 8; ++k) w[k] = Load32(base, obj + 9616 + 4 * k);
    lo = vld1q_u32(w);
    hi = vld1q_u32(w + 4);
  } else {
    lo = vdupq_n_u32(fill);
    hi = lo;
  }
  const uint8x16x2_t table = {{vreinterpretq_u8_u32(lo), vreinterpretq_u8_u32(hi)}};
  std::memset(Host(base, out & ~15u), 0, 16);
  std::memset(Host(base, (out + 16) & ~15u), 0, 16);
  std::memset(Host(base, (out + 32) & ~15u), 0, 16);
  std::memset(Host(base, (out + 48) & ~15u), 0, 16);
  const float32x4_t ca = vdupq_n_f32(PackBits(LvlxWord0(base, kPackConstA)));
  const float32x4_t cb = vdupq_n_f32(PackBits(LvlxWord0(base, kPackConstB)));
  const uint32_t bias_src = own ? Load32(base, Load32(base, holder) + 9568) : Load32(base, kPackDefaultBias);
  const float32x4_t bias = vdupq_n_f32(PackBits(PackRound(bias_src)));
  const uint32_t obj2 = Load32(base, holder);
  const int32_t first = int32_t(Load32(base, list + 4));
  const float32x4_t vx = vdupq_n_f32(PackBits(ctx.v1.u32[3]));
  const float32x4_t vy = vdupq_n_f32(PackBits(ctx.v1.u32[2]));
  const float32x4_t vz = vdupq_n_f32(PackBits(ctx.v1.u32[1]));
  const float32x4_t near_v = vdupq_n_f32(PackBits(LvlxWord0(base, obj2 + 9604)));
  const float32x4_t far_v = vdupq_n_f32(PackBits(LvlxWord0(base, obj2 + 9608)));
  const float32x4_t near2 = vmulq_f32(near_v, near_v);
  const float32x4_t far2 = vmulq_f32(far_v, far_v);
  if constexpr (!kLengths) ctx.lr = 0x8358AE88;
  if (first <= 0) return;
  const float32x4_t floor = kLengths ? PackRaw(base, kPackLengthFloor) : vdupq_n_f32(0.0f);
  PackLoop loop;
  loop.us = Load32(base, list + 20);
  loop.gs = Load32(base, list + 24);
  loop.qs = Load32(base, list + 28);
  loop.ps = Load32(base, list + 32);
  loop.rs = Load32(base, list + 36);
  loop.hs = Load32(base, list + 48);
  loop.ks = Load32(base, list + 52);
  loop.table = table;
  loop.vx = vx;
  loop.vy = vy;
  loop.vz = vz;
  loop.ca = ca;
  loop.cb = cb;
  loop.bias = bias;
  loop.near2 = near2;
  loop.far2 = far2;
  const int32_t n = first;
  const auto mark = [&] {
    MarkCards(base, out & ~15u, n > 128 ? uint32_t(((n - 1) >> 5) + 1) * 16u : 64u);
    if constexpr (kLengths) MarkCards(base, lengths & ~15u, uint32_t(n) * 16u);
  };
  if (PackApart(loop, out, uint32_t(n))) {
    const uint8_t* const masks = Host(base, kPackMaskTable & ~15u);
    const uint32_t total = uint32_t(n);
    for (uint32_t base_step = 0, group = 0; base_step < total; base_step += 32, ++group) {
      uint8_t* dst = Host(base, (out + (group << 4)) & ~15u);
      uint8x16_t acc = vld1q_u8(dst);
      const uint32_t end_k = std::min<uint32_t>(32u, total - base_step);
      for (uint32_t k = 0; k < end_k; ++k) {
        const uint32_t step = base_step + k;
        const uint8x16_t mask = vld1q_u8(masks + (k << 4));
        const PackStep s = PackEval(base, loop, step);
        acc = vbslq_u8(mask, vreinterpretq_u8_u32(s.cull), acc);
        if constexpr (kLengths)
          vst1q_u8(Host(base, (lengths + (step << 4)) & ~15u),
                   vrev32q_u8(vreinterpretq_u8_f32(PackLength(s.dist, floor))));
      }
      vst1q_u8(dst, acc);
    }
    mark();
    return;
  }
  for (int32_t i = 0; i < n; ++i) {
    const uint32_t step = uint32_t(i);
    const PackStep s = PackEval(base, loop, step);
    const uint8x16_t mask = vld1q_u8(Host(base, (kPackMaskTable + ((step & 31) << 4)) & ~15u));
    uint8_t* dst = Host(base, (out + ((step >> 5) << 4)) & ~15u);
    vst1q_u8(dst, vbslq_u8(mask, vreinterpretq_u8_u32(s.cull), vld1q_u8(dst)));
    if constexpr (kLengths)
      vst1q_u8(Host(base, (lengths + (step << 4)) & ~15u),
               vrev32q_u8(vreinterpretq_u8_f32(PackLength(s.dist, floor))));
  }
  mark();
}

void Pack8358AE80(PPCContext& ctx, uint8_t* base) { PackRun<false>(ctx, base); }

void PackLengths8358B310(PPCContext& ctx, uint8_t* base) { PackRun<true>(ctx, base); }

bool PackSameRegs(const PPCContext& a, const PPCContext& b) { return a.r3.u64 == b.r3.u64 && a.r1.u64 == b.r1.u64; }

#endif

}  // namespace

REX_HOOK_RAW(sub_8358AE80) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_pack)) && PackRunnable(ctx, base)) {
    if (CheckNow()) [[unlikely]] {
      const uint32_t size = PackRegionSize(ctx, base);
      if (size <= (1u << 20)) {
        Differential(g_pack, ctx, base, __imp__sub_8358AE80, {{ctx.r3.u32 & ~15u, size}}, PackSameRegs,
                     Pack8358AE80);
        return;
      }
    }
    Pack8358AE80(ctx, base);
    return;
  }
#endif
  __imp__sub_8358AE80(ctx, base);
}

void PackLengthsOriginal(PPCContext& ctx, uint8_t* base) { __imp__sub_8358B310(ctx, base); }

REX_HOOK_RAW(sub_8358B310) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_pack_lengths))) {
    if (PackLengthsRunnable(ctx, base)) [[likely]] {
      if (CheckNow()) [[unlikely]] {
        const uint32_t size = PackRegionSize(ctx, base);
        const uint32_t n = uint32_t(std::max(int32_t(Load32(base, ctx.r5.u32 + 4)), 0));
        if (size <= (1u << 20) && n <= (1u << 16)) {
          Differential(g_pack_lengths, ctx, base, PackLengthsOriginal,
                       {{ctx.r3.u32 & ~15u, size}, {ctx.r6.u32 & ~15u, n * 16}}, PackSameRegs, PackLengths8358B310);
          return;
        }
      }
      PackLengths8358B310(ctx, base);
      return;
    }
  }
#endif
  __imp__sub_8358B310(ctx, base);
}

namespace {

#if defined(__aarch64__)

inline uint32x4_t GatherLd(uint8_t* base, uint32_t a) {
  return vreinterpretq_u32_u8(vrev32q_u8(vld1q_u8(Host(base, a & ~15u))));
}

inline void GatherSt(uint8_t* base, uint32_t a, uint32x4_t v) {
  vst1q_u8(Host(base, a & ~15u), vrev32q_u8(vreinterpretq_u8_u32(v)));
}

inline uint32_t GatherRotl(uint32_t v, int n) { return (v << n) | (v >> ((32 - n) & 31)); }

inline float32x4_t GatherF(uint32x4_t v) { return vreinterpretq_f32_u32(v); }

inline uint32x4_t GatherU(float32x4_t v) { return vreinterpretq_u32_f32(v); }

inline uint32x4_t GatherMul(uint32x4_t a, uint32x4_t b) { return GatherU(vmulq_f32(GatherF(a), GatherF(b))); }

inline uint32x4_t GatherAdd(uint32x4_t a, uint32x4_t b) { return GatherU(vaddq_f32(GatherF(a), GatherF(b))); }

inline uint32x4_t GatherMadd(uint32x4_t a, uint32x4_t b, uint32x4_t c) {
  return GatherU(NrFma(GatherF(a), GatherF(b), GatherF(c)));
}

inline uint32x4_t GatherNmsub(uint32x4_t a, uint32x4_t b, uint32x4_t c) {
  return GatherU(NrFnms(GatherF(a), GatherF(b), GatherF(c)));
}

template <int L>
inline uint32x4_t GatherMulLane(uint32x4_t a, uint32x4_t s) {
  return GatherU(vmulq_laneq_f32(GatherF(a), GatherF(s), L));
}

template <int L>
inline uint32x4_t GatherMaddLane(uint32x4_t a, uint32x4_t s, uint32x4_t c) {
  return GatherU(NrFma(GatherF(a), vdupq_laneq_f32(GatherF(s), L), GatherF(c)));
}

template <int A, int B, int C, int D>
inline uint32x4_t GatherPerm(uint32x4_t v) {
  return __builtin_shufflevector(v, v, A, B, C, D);
}

inline void GatherStore32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(base, a), &v, 4);
}

struct GatherHeader {
  uint32_t poses, lists, parents, source, out, world, bytes, pairs;
  uint8_t skip, copied;
};

inline GatherHeader GatherRead(const PPCContext& ctx, uint8_t* base) {
  const uint32_t h = ctx.r3.u32;
  GatherHeader g;
  g.out = Load32(base, h + 16);
  g.bytes = Load32(base, h + 20) << 6;
  g.poses = Load32(base, h + 0);
  g.lists = Load32(base, h + 4);
  g.world = g.bytes + g.out;
  g.parents = Load32(base, h + 8);
  g.source = Load32(base, h + 12);
  g.pairs = Load32(base, h + 24);
  g.skip = *Host(base, h + 28);
  g.copied = *Host(base, h + 32);
  return g;
}

__attribute__((noinline)) uint32_t GatherTranslations(uint8_t* base, uint32_t r11, uint32_t n, uint32_t r29,
                                                      uint32_t r31) {
  r31 &= ~15u;
  const uint32x4_t kGatherOnes = vdupq_n_u32(0xFFFFFFFFu);
  for (uint32_t k = 0; k < n; ++k) {
    const uint32_t gP1_1 = uint32_t(Load16(base, r11 + 2u));
    const uint32_t gP1_2 = uint32_t(Load16(base, r11 + 6u));
    const uint32_t gP1_3 = uint32_t(Load16(base, r11 + 10u));
    const uint32_t gP1_4 = GatherRotl(gP1_1, 6);
    const uint32_t gP1_5 = uint32_t(Load16(base, r11 + 14u));
    const uint32_t gP1_6 = GatherRotl(gP1_2, 6);
    const uint32_t gP1_7 = uint32_t(Load16(base, r11 + 0u));
    const uint32_t gP1_8 = gP1_4 + r31;
    const uint32_t gP1_9 = uint32_t(Load16(base, r11 + 4u));
    const uint32_t gP1_10 = GatherRotl(gP1_3, 6);
    const uint32_t gP1_11 = uint32_t(Load16(base, r11 + 8u));
    const uint32_t gP1_12 = GatherRotl(gP1_5, 6);
    const uint32_t gP1_13 = uint32_t(Load16(base, r11 + 12u));
    const uint32_t gP1_14 = gP1_6 + r31;
    const uint32_t gP1_15 = gP1_8 + uint32_t(48);
    const uint32_t gP1_16 = gP1_10 + r31;
    const uint32x4_t vP1_17 = GatherLd(base, gP1_7 + r29);
    const uint32_t gP1_18 = gP1_12 + r31;
    const uint32x4_t vP1_19 = GatherLd(base, gP1_9 + r29);
    const uint32_t gP1_20 = gP1_14 + uint32_t(48);
    const uint32x4_t vP1_21 = GatherLd(base, gP1_11 + r29);
    const uint32_t gP1_22 = gP1_16 + uint32_t(48);
    const uint32x4_t vP1_23 = vceqq_u32(vP1_17, kGatherOnes);
    const uint32_t gP1_24 = gP1_18 + uint32_t(48);
    const uint32x4_t vP1_25 = GatherLd(base, gP1_13 + r29);
    const uint32x4_t vP1_26 = vceqq_u32(vP1_19, kGatherOnes);
    const uint32x4_t vP1_27 = GatherLd(base, 0u + gP1_15);
    const uint32x4_t vP1_28 = vceqq_u32(vP1_21, kGatherOnes);
    const uint32_t gP1_29 = r11 + uint32_t(16);
    const uint32x4_t vP1_30 = vceqq_u32(vP1_25, kGatherOnes);
    const uint32x4_t vP1_31 = GatherLd(base, 0u + gP1_20);
    const uint32x4_t vP1_32 = GatherLd(base, 0u + gP1_22);
    const uint32x4_t vP1_33 = vbslq_u32(vP1_23, vP1_27, vP1_17);
    const uint32x4_t vP1_34 = GatherLd(base, 0u + gP1_24);
    const uint32x4_t vP1_35 = vbslq_u32(vP1_26, vP1_31, vP1_19);
    const uint32x4_t vP1_36 = vbslq_u32(vP1_28, vP1_32, vP1_21);
    const uint32x4_t vP1_37 = vbslq_u32(vP1_30, vP1_34, vP1_25);
    GatherSt(base, 0u + gP1_15, vP1_33);
    GatherSt(base, 0u + gP1_20, vP1_35);
    GatherSt(base, 0u + gP1_22, vP1_36);
    GatherSt(base, 0u + gP1_24, vP1_37);
    r11 = gP1_29;
  }
  return r11;
}

__attribute__((noinline)) uint32_t GatherRotations(uint8_t* base, uint32_t r11, uint32_t n, uint32_t r29,
                                                   uint32_t r31) {
  r31 &= ~15u;
  const uint32x4_t kGatherOnes = vdupq_n_u32(0xFFFFFFFFu);
  const uint32x4_t kGatherOne = vdupq_n_u32(0x3F800000u);
  const uint32x4_t kGatherPacked = vcombine_u32(vdup_n_u32(0), vdup_n_u32(0xFFFFFFFFu));
  const uint32x4_t kGatherLane0 = vsetq_lane_u32(0xFFFFFFFFu, vdupq_n_u32(0), 0);
  for (uint32_t k = 0; k < n; ++k) {
    const uint32_t gP2_1 = uint32_t(Load16(base, r11 + 0u));
    const uint32_t gP2_2 = uint32_t(Load16(base, r11 + 4u));
    const uint32_t gP2_3 = uint32_t(Load16(base, r11 + 2u));
    const uint32_t gP2_4 = uint32_t(Load16(base, r11 + 6u));
    const uint32_t gP2_5 = uint32_t(Load16(base, r11 + 10u));
    const uint32_t gP2_6 = GatherRotl(gP2_3, 6);
    const uint32x4_t vP2_7 = GatherLd(base, gP2_1 + r29);
    const uint32_t gP2_8 = uint32_t(Load16(base, r11 + 14u));
    const uint32x4_t vP2_9 = GatherAdd(vP2_7, vP2_7);
    const uint32x4_t vP2_10 = GatherLd(base, gP2_2 + r29);
    const uint32x4_t vP2_11 = GatherPerm<1, 2, 0, 3>(vP2_7);
    const uint32x4_t vP2_12 = GatherAdd(vP2_10, vP2_10);
    const uint32x4_t vP2_13 = vdupq_laneq_u32(vP2_7, 3);
    const uint32_t gP2_14 = uint32_t(Load16(base, r11 + 8u));
    const uint32x4_t vP2_15 = GatherPerm<2, 0, 1, 3>(vP2_7);
    const uint32_t gP2_16 = GatherRotl(gP2_4, 6);
    const uint32_t gP2_17 = GatherRotl(gP2_5, 6);
    const uint32_t gP2_18 = GatherRotl(gP2_8, 6);
    const uint32_t gP2_19 = gP2_6 + r31;
    const uint32_t gP2_20 = gP2_16 + r31;
    const uint32x4_t vP2_21 = GatherLd(base, gP2_14 + r29);
    const uint32_t gP2_22 = gP2_17 + r31;
    const uint32_t gP2_23 = uint32_t(Load16(base, r11 + 12u));
    const uint32_t gP2_24 = gP2_18 + r31;
    const uint32_t gP2_25 = gP2_19 + uint32_t(16);
    const uint32x4_t vP2_26 = GatherPerm<1, 2, 0, 3>(vP2_10);
    const uint32_t gP2_27 = gP2_19 + uint32_t(32);
    const uint32x4_t vP2_28 = vdupq_laneq_u32(vP2_10, 3);
    const uint32x4_t vP2_29 = GatherPerm<1, 2, 0, 3>(vP2_9);
    const uint32x4_t vP2_30 = GatherMul(vP2_11, vP2_9);
    const uint32x4_t vP2_31 = GatherPerm<2, 0, 1, 3>(vP2_9);
    const uint32_t gP2_32 = gP2_20 + uint32_t(16);
    const uint32_t gP2_33 = gP2_20 + uint32_t(32);
    const uint32x4_t vP2_34 = GatherPerm<1, 2, 0, 3>(vP2_12);
    const uint32_t gP2_35 = gP2_22 + uint32_t(16);
    const uint32x4_t vP2_36 = GatherLd(base, 0u + gP2_19);
    const uint32x4_t vP2_37 = GatherMulLane<3>(vP2_29, vP2_7);
    const uint32_t gP2_38 = gP2_22 + uint32_t(32);
    const uint32_t gP2_39 = gP2_24 + uint32_t(16);
    const uint32x4_t vP2_40 = GatherLd(base, 0u + gP2_20);
    const uint32_t gP2_41 = gP2_24 + uint32_t(32);
    const uint32x4_t vP2_42 = GatherLd(base, gP2_23 + r29);
    const uint32x4_t vP2_43 = GatherNmsub(vP2_29, vP2_11, kGatherOne);
    const uint32x4_t vP2_44 = GatherLd(base, 0u + gP2_25);
    const uint32x4_t vP2_45 = GatherLd(base, 0u + gP2_27);
    const uint32x4_t vP2_46 = GatherMul(vP2_26, vP2_12);
    const uint32x4_t vP2_47 = GatherLd(base, 0u + gP2_32);
    const uint32x4_t vP2_48 = GatherPerm<2, 0, 1, 3>(vP2_12);
    const uint32x4_t vP2_49 = GatherLd(base, 0u + gP2_33);
    const uint32x4_t vP2_50 = GatherMulLane<3>(vP2_34, vP2_10);
    const uint32x4_t vP2_51 = GatherNmsub(vP2_13, vP2_31, vP2_30);
    const uint32x4_t vP2_52 = GatherLd(base, 0u + gP2_22);
    const uint32x4_t vP2_53 = GatherLd(base, 0u + gP2_35);
    const uint32x4_t vP2_54 = GatherLd(base, 0u + gP2_38);
    const uint32x4_t vP2_55 = GatherLd(base, 0u + gP2_24);
    const uint32x4_t vP2_56 = GatherMadd(vP2_15, vP2_9, vP2_37);
    const uint32x4_t vP2_57 = GatherLd(base, 0u + gP2_39);
    const uint32x4_t vP2_58 = GatherLd(base, 0u + gP2_41);
    const uint32x4_t vP2_59 = GatherNmsub(vP2_31, vP2_15, vP2_43);
    const uint32x4_t vP2_60 = vbslq_u32(kGatherLane0, vP2_59, vP2_56);
    const uint32x4_t vP2_61 = vbslq_u32(kGatherPacked, vP2_51, vP2_60);
    const uint32x4_t vP2_62 = GatherAdd(vP2_21, vP2_21);
    const uint32x4_t vP2_63 = GatherNmsub(vP2_34, vP2_26, kGatherOne);
    const uint32x4_t vP2_64 = GatherPerm<2, 0, 1, 3>(vP2_10);
    const uint32x4_t vP2_65 = vbslq_u32(kGatherLane0, vP2_51, vP2_59);
    const uint32x4_t vP2_66 = GatherNmsub(vP2_28, vP2_48, vP2_46);
    const uint32x4_t vP2_67 = GatherPerm<1, 2, 0, 3>(vP2_62);
    const uint32x4_t vP2_68 = vdupq_laneq_u32(vP2_21, 3);
    const uint32x4_t vP2_69 = vbslq_u32(kGatherLane0, vP2_56, vP2_51);
    const uint32x4_t vP2_70 = GatherPerm<1, 2, 0, 3>(vP2_21);
    const uint32x4_t vP2_71 = GatherPerm<2, 0, 1, 3>(vP2_21);
    const uint32x4_t vP2_72 = GatherPerm<2, 0, 1, 3>(vP2_62);
    const uint32x4_t vP2_73 = GatherMulLane<3>(vP2_67, vP2_21);
    const uint32x4_t vP2_74 = vbslq_u32(kGatherPacked, vP2_59, vP2_69);
    const uint32x4_t vP2_75 = GatherMul(vP2_70, vP2_62);
    const uint32x4_t vP2_76 = GatherMadd(vP2_64, vP2_12, vP2_50);
    const uint32x4_t vP2_77 = GatherAdd(vP2_42, vP2_42);
    const uint32x4_t vP2_78 = GatherNmsub(vP2_48, vP2_64, vP2_63);
    const uint32x4_t vP2_79 = GatherPerm<1, 2, 0, 3>(vP2_42);
    const uint32x4_t vP2_80 = GatherNmsub(vP2_67, vP2_70, kGatherOne);
    const uint32x4_t vP2_81 = vdupq_laneq_u32(vP2_42, 3);
    const uint32x4_t vP2_82 = vbslq_u32(kGatherPacked, vP2_56, vP2_65);
    const uint32x4_t vP2_83 = GatherPerm<2, 0, 1, 3>(vP2_42);
    const uint32_t gP2_84 = r11 + uint32_t(16);
    const uint32x4_t vP2_85 = GatherMadd(vP2_71, vP2_62, vP2_73);
    const uint32x4_t vP2_86 = GatherMul(vP2_79, vP2_77);
    const uint32x4_t vP2_87 = GatherPerm<1, 2, 0, 3>(vP2_77);
    const uint32x4_t vP2_88 = GatherPerm<2, 0, 1, 3>(vP2_77);
    const uint32x4_t vP2_89 = vbslq_u32(kGatherLane0, vP2_76, vP2_66);
    const uint32x4_t vP2_90 = vbslq_u32(kGatherLane0, vP2_66, vP2_78);
    const uint32x4_t vP2_91 = vbslq_u32(kGatherLane0, vP2_78, vP2_76);
    const uint32x4_t vP2_92 = vbslq_u32(kGatherPacked, vP2_76, vP2_90);
    const uint32x4_t vP2_93 = GatherMulLane<3>(vP2_87, vP2_42);
    const uint32x4_t vP2_94 = vbslq_u32(kGatherPacked, vP2_66, vP2_91);
    const uint32x4_t vP2_95 = vbslq_u32(kGatherPacked, vP2_78, vP2_89);
    const uint32x4_t vP2_96 = GatherNmsub(vP2_72, vP2_71, vP2_80);
    const uint32x4_t vP2_97 = GatherNmsub(vP2_68, vP2_72, vP2_75);
    const uint32x4_t vP2_98 = GatherNmsub(vP2_81, vP2_88, vP2_86);
    const uint32x4_t vP2_99 = GatherNmsub(vP2_87, vP2_79, kGatherOne);
    const uint32x4_t vP2_100 = GatherMadd(vP2_83, vP2_77, vP2_93);
    const uint32x4_t vP2_101 = GatherNmsub(vP2_88, vP2_83, vP2_99);
    const uint32x4_t vP2_102 = vbslq_u32(kGatherLane0, vP2_96, vP2_85);
    const uint32x4_t vP2_103 = vbslq_u32(kGatherLane0, vP2_97, vP2_96);
    const uint32x4_t vP2_104 = vbslq_u32(kGatherLane0, vP2_85, vP2_97);
    const uint32x4_t vP2_105 = vbslq_u32(kGatherLane0, vP2_100, vP2_98);
    const uint32x4_t vP2_106 = vceqq_u32(vP2_7, kGatherOnes);
    const uint32x4_t vP2_107 = vbslq_u32(kGatherPacked, vP2_85, vP2_103);
    const uint32x4_t vP2_108 = vbslq_u32(kGatherLane0, vP2_101, vP2_100);
    const uint32x4_t vP2_109 = vbslq_u32(kGatherPacked, vP2_97, vP2_102);
    const uint32x4_t vP2_110 = vbslq_u32(kGatherLane0, vP2_98, vP2_101);
    const uint32x4_t vP2_111 = vbslq_u32(kGatherPacked, vP2_101, vP2_105);
    const uint32x4_t vP2_112 = vceqq_u32(vP2_10, kGatherOnes);
    const uint32x4_t vP2_113 = vbslq_u32(kGatherPacked, vP2_96, vP2_104);
    const uint32x4_t vP2_114 = vbslq_u32(kGatherPacked, vP2_100, vP2_110);
    const uint32x4_t vP2_115 = vceqq_u32(vP2_21, kGatherOnes);
    const uint32x4_t vP2_116 = vbslq_u32(vP2_106, vP2_44, vP2_82);
    const uint32x4_t vP2_117 = vbslq_u32(vP2_106, vP2_45, vP2_74);
    const uint32x4_t vP2_118 = vbslq_u32(vP2_106, vP2_36, vP2_61);
    const uint32x4_t vP2_119 = vbslq_u32(vP2_112, vP2_49, vP2_95);
    const uint32x4_t vP2_120 = vceqq_u32(vP2_42, kGatherOnes);
    GatherSt(base, 0u + gP2_25, vP2_116);
    const uint32x4_t vP2_121 = vbslq_u32(kGatherPacked, vP2_98, vP2_108);
    GatherSt(base, 0u + gP2_27, vP2_117);
    const uint32x4_t vP2_122 = vbslq_u32(vP2_112, vP2_40, vP2_94);
    GatherSt(base, 0u + gP2_19, vP2_118);
    const uint32x4_t vP2_123 = vbslq_u32(vP2_115, vP2_52, vP2_109);
    GatherSt(base, 0u + gP2_33, vP2_119);
    const uint32x4_t vP2_124 = vbslq_u32(vP2_115, vP2_53, vP2_107);
    const uint32x4_t vP2_125 = vbslq_u32(vP2_112, vP2_47, vP2_92);
    const uint32x4_t vP2_126 = vbslq_u32(vP2_115, vP2_54, vP2_113);
    GatherSt(base, 0u + gP2_20, vP2_122);
    const uint32x4_t vP2_127 = vbslq_u32(vP2_120, vP2_55, vP2_121);
    const uint32x4_t vP2_128 = vbslq_u32(vP2_120, vP2_57, vP2_114);
    const uint32x4_t vP2_129 = vbslq_u32(vP2_120, vP2_58, vP2_111);
    GatherSt(base, 0u + gP2_32, vP2_125);
    GatherSt(base, 0u + gP2_22, vP2_123);
    GatherSt(base, 0u + gP2_35, vP2_124);
    GatherSt(base, 0u + gP2_38, vP2_126);
    GatherSt(base, 0u + gP2_24, vP2_127);
    GatherSt(base, 0u + gP2_39, vP2_128);
    GatherSt(base, 0u + gP2_41, vP2_129);
    r11 = gP2_84;
  }
  return r11;
}

__attribute__((noinline)) void GatherScales(uint8_t* base, uint32_t r11, uint32_t n, uint32_t r29, uint32_t r31) {
  r31 &= ~15u;
  const uint32x4_t kGatherOnes = vdupq_n_u32(0xFFFFFFFFu);
  for (uint32_t k = 0; k < n; ++k) {
    const uint32_t gP3_1 = uint32_t(Load16(base, r11 + 4u));
    const uint32_t gP3_2 = uint32_t(Load16(base, r11 + 2u));
    const uint32_t gP3_3 = GatherRotl(gP3_1, 6);
    const uint32_t gP3_4 = uint32_t(Load16(base, r11 + 8u));
    const uint32_t gP3_5 = uint32_t(Load16(base, r11 + 6u));
    const uint32_t gP3_6 = uint32_t(Load16(base, r11 + 10u));
    const uint32_t gP3_7 = gP3_3 + r31;
    const uint32_t gP3_8 = uint32_t(Load16(base, r11 + 14u));
    const uint32_t gP3_9 = GatherRotl(gP3_4, 6);
    const uint32_t gP3_10 = uint32_t(Load16(base, r11 + 12u));
    const uint32x4_t vP3_11 = GatherLd(base, gP3_2 + r29);
    const uint32_t gP3_12 = r11 + 16u;
    const uint32_t gP3_13 = uint32_t(Load16(base, gP3_12));
    const uint32_t gP3_14 = gP3_7 + uint32_t(16);
    const uint32_t gP3_15 = GatherRotl(gP3_10, 6);
    const uint32_t gP3_17 = GatherRotl(gP3_13, 6);
    const uint32_t gP3_19 = gP3_9 + r31;
    const uint32x4_t vP3_20 = GatherLd(base, 0u + gP3_7);
    const uint32_t gP3_21 = gP3_15 + r31;
    const uint32x4_t vP3_22 = GatherLd(base, gP3_5 + r29);
    const uint32_t gP3_23 = gP3_17 + r31;
    const uint32x4_t vP3_24 = GatherLd(base, 0u + gP3_14);
    const uint32_t gP3_25 = gP3_7 + uint32_t(32);
    const uint32x4_t vP3_26 = GatherLd(base, gP3_6 + r29);
    const uint32x4_t vP3_27 = GatherLd(base, gP3_8 + r29);
    const uint32x4_t vP3_28 = GatherMulLane<0>(vP3_20, vP3_11);
    const uint32_t gP3_29 = gP3_19 + uint32_t(16);
    const uint32x4_t vP3_30 = GatherMulLane<1>(vP3_24, vP3_11);
    const uint32_t gP3_31 = gP3_19 + uint32_t(32);
    const uint32x4_t vP3_34 = GatherLd(base, 0u + gP3_19);
    const uint32x4_t vP3_36 = GatherLd(base, 0u + gP3_25);
    const uint32x4_t vP3_38 = vceqq_u32(vP3_11, kGatherOnes);
    const uint32x4_t vP3_39 = GatherLd(base, 0u + gP3_29);
    const uint32x4_t vP3_40 = GatherMulLane<2>(vP3_36, vP3_11);
    const uint32x4_t vP3_41 = GatherLd(base, 0u + gP3_31);
    const uint32x4_t vP3_42 = GatherMulLane<0>(vP3_34, vP3_22);
    const uint32x4_t vP3_43 = GatherMulLane<1>(vP3_39, vP3_22);
    const uint32x4_t vP3_45 = GatherMulLane<2>(vP3_41, vP3_22);
    const uint32x4_t vP3_46 = GatherLd(base, 0u + gP3_21);
    const uint32_t gP3_47 = gP3_21 + uint32_t(16);
    const uint32_t gP3_49 = gP3_21 + uint32_t(32);
    const uint32x4_t vP3_51 = vbslq_u32(vP3_38, vP3_20, vP3_28);
    const uint32x4_t vP3_52 = GatherMulLane<0>(vP3_46, vP3_26);
    const uint32x4_t vP3_53 = vbslq_u32(vP3_38, vP3_24, vP3_30);
    const uint32_t gP3_54 = gP3_23 + uint32_t(16);
    const uint32x4_t vP3_55 = vceqq_u32(vP3_22, kGatherOnes);
    const uint32_t gP3_56 = gP3_23 + uint32_t(32);
    const uint32x4_t vP3_58 = vceqq_u32(vP3_26, kGatherOnes);
    const uint32x4_t vP3_60 = GatherLd(base, 0u + gP3_23);
    const uint32x4_t vP3_62 = GatherLd(base, 0u + gP3_47);
    const uint32x4_t vP3_63 = vbslq_u32(vP3_38, vP3_36, vP3_40);
    const uint32x4_t vP3_64 = GatherLd(base, 0u + gP3_49);
    const uint32x4_t vP3_65 = vbslq_u32(vP3_55, vP3_34, vP3_42);
    const uint32x4_t vP3_66 = GatherLd(base, 0u + gP3_54);
    const uint32x4_t vP3_67 = vbslq_u32(vP3_55, vP3_39, vP3_43);
    const uint32x4_t vP3_68 = GatherLd(base, 0u + gP3_56);
    const uint32x4_t vP3_69 = vbslq_u32(vP3_55, vP3_41, vP3_45);
    GatherSt(base, 0u + gP3_14, vP3_53);
    GatherSt(base, 0u + gP3_7, vP3_51);
    const uint32x4_t vP3_70 = GatherMulLane<0>(vP3_60, vP3_27);
    GatherSt(base, 0u + gP3_25, vP3_63);
    const uint32x4_t vP3_71 = GatherMulLane<1>(vP3_62, vP3_26);
    const uint32x4_t vP3_72 = GatherMulLane<2>(vP3_64, vP3_26);
    const uint32x4_t vP3_73 = vbslq_u32(vP3_58, vP3_46, vP3_52);
    const uint32x4_t vP3_74 = GatherMulLane<1>(vP3_66, vP3_27);
    GatherSt(base, 0u + gP3_19, vP3_65);
    const uint32x4_t vP3_75 = GatherMulLane<2>(vP3_68, vP3_27);
    GatherSt(base, 0u + gP3_29, vP3_67);
    const uint32x4_t vP3_76 = vceqq_u32(vP3_27, kGatherOnes);
    GatherSt(base, 0u + gP3_31, vP3_69);
    GatherSt(base, 0u + gP3_21, vP3_73);
    const uint32x4_t vP3_77 = vbslq_u32(vP3_58, vP3_62, vP3_71);
    const uint32x4_t vP3_78 = vbslq_u32(vP3_58, vP3_64, vP3_72);
    const uint32x4_t vP3_79 = vbslq_u32(vP3_76, vP3_60, vP3_70);
    const uint32x4_t vP3_80 = vbslq_u32(vP3_76, vP3_66, vP3_74);
    const uint32x4_t vP3_81 = vbslq_u32(vP3_76, vP3_68, vP3_75);
    GatherSt(base, 0u + gP3_47, vP3_77);
    GatherSt(base, 0u + gP3_49, vP3_78);
    GatherSt(base, 0u + gP3_23, vP3_79);
    GatherSt(base, 0u + gP3_54, vP3_80);
    GatherSt(base, 0u + gP3_56, vP3_81);
    r11 = gP3_12;
  }
}

__attribute__((noinline)) void GatherHierarchy(uint8_t* base, uint32_t r8, uint32_t n, uint32_t r31, uint32_t r30) {
  r31 &= ~15u;
  r30 &= ~15u;
  const uint32_t r9 = 16, r10 = 32, r11 = 48;
  for (uint32_t k = 0; k < n; ++k) {
    const uint32_t gP4_1 = uint32_t(Load16(base, r8 + 6u));
    const uint32_t gP4_2 = uint32_t(Load16(base, r8 + 2u));
    const uint32_t gP4_3 = uint32_t(Load16(base, r8 + 4u));
    const uint32_t gP4_4 = GatherRotl(gP4_1, 6);
    const uint32_t gP4_5 = GatherRotl(gP4_2, 6);
    const uint32_t gP4_6 = uint32_t(Load16(base, r8 + 10u));
    const uint32_t gP4_7 = uint32_t(Load16(base, r8 + 12u));
    const uint32_t gP4_8 = GatherRotl(gP4_3, 6);
    const uint32_t gP4_9 = uint32_t(Load16(base, r8 + 14u));
    const uint32_t gP4_10 = gP4_5 + r31;
    const uint32_t gP4_11 = uint32_t(Load16(base, r8 + 8u));
    const uint32_t gP4_12 = gP4_4 + r31;
    const uint32_t gP4_13 = r8 + 16u;
    const uint32_t gP4_14 = uint32_t(Load16(base, gP4_13));
    const uint32_t gP4_15 = GatherRotl(gP4_6, 6);
    const uint32x4_t vP4_16 = GatherLd(base, gP4_5 + r31);
    const uint32_t gP4_17 = GatherRotl(gP4_11, 6);
    const uint32_t gP4_18 = GatherRotl(gP4_14, 6);
    const uint32x4_t vP4_19 = GatherLd(base, gP4_4 + r31);
    const uint32_t gP4_20 = gP4_8 + r30;
    const uint32_t gP4_22 = GatherRotl(gP4_7, 6);
    const uint32x4_t vP4_23 = GatherLd(base, gP4_10 + r9);
    const uint32x4_t vP4_24 = GatherLd(base, gP4_10 + r10);
    const uint32_t gP4_25 = gP4_17 + r30;
    const uint32x4_t vP4_26 = GatherLd(base, gP4_10 + r11);
    const uint32_t gP4_27 = GatherRotl(gP4_9, 6);
    const uint32x4_t vP4_28 = GatherLd(base, gP4_12 + r9);
    const uint32_t gP4_29 = gP4_22 + r30;
    const uint32x4_t vP4_30 = GatherLd(base, 0u + gP4_20);
    const uint32x4_t vP4_32 = GatherMulLane<0>(vP4_30, vP4_16);
    const uint32x4_t vP4_33 = GatherLd(base, gP4_12 + r10);
    const uint32x4_t vP4_34 = GatherLd(base, gP4_12 + r11);
    const uint32x4_t vP4_36 = GatherLd(base, gP4_15 + r31);
    const uint32_t gP4_38 = gP4_15 + r31;
    const uint32_t gP4_40 = gP4_27 + r31;
    const uint32_t gP4_42 = gP4_18 + r30;
    const uint32x4_t vP4_45 = GatherLd(base, gP4_20 + r11);
    const uint32x4_t vP4_47 = GatherLd(base, 0u + gP4_25);
    const uint32x4_t vP4_49 = GatherLd(base, gP4_25 + r11);
    const uint32x4_t vP4_50 = GatherLd(base, gP4_20 + r9);
    const uint32x4_t vP4_51 = GatherMaddLane<0>(vP4_30, vP4_26, vP4_45);
    const uint32x4_t vP4_52 = GatherLd(base, 0u + gP4_29);
    const uint32x4_t vP4_53 = GatherMulLane<0>(vP4_30, vP4_23);
    const uint32x4_t vP4_54 = GatherMulLane<0>(vP4_30, vP4_24);
    const uint32x4_t vP4_55 = GatherLd(base, gP4_20 + r10);
    const uint32x4_t vP4_56 = GatherMaddLane<0>(vP4_47, vP4_34, vP4_49);
    const uint32x4_t vP4_57 = GatherLd(base, gP4_27 + r31);
    const uint32x4_t vP4_58 = GatherMulLane<0>(vP4_47, vP4_19);
    const uint32x4_t vP4_59 = GatherLd(base, gP4_18 + r30);
    const uint32x4_t vP4_60 = GatherMulLane<0>(vP4_47, vP4_28);
    const uint32x4_t vP4_61 = GatherLd(base, gP4_38 + r9);
    const uint32x4_t vP4_62 = GatherMulLane<0>(vP4_47, vP4_33);
    const uint32x4_t vP4_63 = GatherLd(base, gP4_38 + r10);
    const uint32x4_t vP4_64 = GatherLd(base, gP4_38 + r11);
    const uint32_t gP4_65 = gP4_5 + r30;
    const uint32x4_t vP4_66 = GatherLd(base, gP4_40 + r9);
    const uint32x4_t vP4_68 = GatherLd(base, gP4_40 + r10);
    const uint32x4_t vP4_70 = GatherLd(base, gP4_40 + r11);
    const uint32x4_t vP4_71 = GatherMulLane<0>(vP4_52, vP4_36);
    const uint32x4_t vP4_72 = GatherLd(base, gP4_25 + r9);
    const uint32x4_t vP4_74 = GatherLd(base, gP4_25 + r10);
    const uint32x4_t vP4_76 = GatherLd(base, gP4_29 + r9);
    const uint32x4_t vP4_78 = GatherLd(base, gP4_29 + r10);
    const uint32x4_t vP4_79 = GatherMaddLane<1>(vP4_50, vP4_16, vP4_32);
    const uint32x4_t vP4_80 = GatherLd(base, gP4_29 + r11);
    const uint32x4_t vP4_82 = GatherLd(base, gP4_42 + r9);
    const uint32x4_t vP4_83 = GatherMaddLane<1>(vP4_50, vP4_23, vP4_53);
    const uint32x4_t vP4_86 = GatherMaddLane<1>(vP4_50, vP4_26, vP4_51);
    const uint32x4_t vP4_87 = GatherMaddLane<1>(vP4_72, vP4_28, vP4_60);
    const uint32x4_t vP4_89 = GatherMaddLane<1>(vP4_72, vP4_33, vP4_62);
    const uint32x4_t vP4_91 = GatherMaddLane<1>(vP4_72, vP4_19, vP4_58);
    const uint32x4_t vP4_93 = GatherMaddLane<1>(vP4_72, vP4_34, vP4_56);
    const uint32x4_t vP4_95 = GatherMulLane<0>(vP4_52, vP4_61);
    const uint32x4_t vP4_97 = GatherMaddLane<1>(vP4_50, vP4_24, vP4_54);
    const uint32x4_t vP4_99 = GatherMaddLane<2>(vP4_55, vP4_16, vP4_79);
    const uint32x4_t vP4_101 = GatherMaddLane<1>(vP4_76, vP4_36, vP4_71);
    const uint32_t gP4_104 = gP4_4 + r30;
    const uint32_t gP4_106 = gP4_15 + r30;
    const uint32x4_t vP4_107 = GatherMaddLane<2>(vP4_55, vP4_23, vP4_83);
    const uint32x4_t vP4_109 = GatherMaddLane<2>(vP4_55, vP4_26, vP4_86);
    const uint32x4_t vP4_111 = GatherLd(base, gP4_42 + r11);
    const uint32x4_t vP4_112 = GatherMaddLane<2>(vP4_74, vP4_28, vP4_87);
    const uint32x4_t vP4_113 = GatherMaddLane<2>(vP4_74, vP4_33, vP4_89);
    const uint32x4_t vP4_115 = GatherMaddLane<2>(vP4_74, vP4_19, vP4_91);
    const uint32x4_t vP4_117 = GatherMaddLane<2>(vP4_74, vP4_34, vP4_93);
    const uint32x4_t vP4_119 = GatherMaddLane<1>(vP4_76, vP4_61, vP4_95);
    const uint32x4_t vP4_121 = GatherMaddLane<2>(vP4_55, vP4_24, vP4_97);
    const uint32x4_t vP4_123 = GatherLd(base, gP4_42 + r10);
    const uint32_t gP4_124 = gP4_27 + r30;
    GatherSt(base, gP4_5 + r30, vP4_99);
    const uint32x4_t vP4_125 = GatherMaddLane<2>(vP4_78, vP4_36, vP4_101);
    const uint32x4_t vP4_126 = GatherMulLane<0>(vP4_59, vP4_68);
    GatherSt(base, gP4_65 + r9, vP4_107);
    const uint32x4_t vP4_128 = GatherMaddLane<0>(vP4_52, vP4_64, vP4_80);
    GatherSt(base, gP4_65 + r11, vP4_109);
    const uint32x4_t vP4_130 = GatherMulLane<0>(vP4_59, vP4_66);
    const uint32x4_t vP4_131 = GatherMaddLane<2>(vP4_78, vP4_61, vP4_119);
    const uint32x4_t vP4_133 = GatherMulLane<0>(vP4_52, vP4_63);
    GatherSt(base, gP4_65 + r10, vP4_121);
    GatherSt(base, gP4_4 + r30, vP4_115);
    GatherSt(base, gP4_104 + r10, vP4_113);
    GatherSt(base, gP4_104 + r9, vP4_112);
    const uint32x4_t vP4_136 = GatherMaddLane<0>(vP4_59, vP4_70, vP4_111);
    GatherSt(base, gP4_104 + r11, vP4_117);
    const uint32x4_t vP4_137 = GatherMulLane<0>(vP4_59, vP4_57);
    GatherSt(base, gP4_15 + r30, vP4_125);
    const uint32x4_t vP4_144 = GatherMaddLane<1>(vP4_82, vP4_66, vP4_130);
    GatherSt(base, gP4_106 + r9, vP4_131);
    const uint32x4_t vP4_145 = GatherMaddLane<1>(vP4_76, vP4_63, vP4_133);
    const uint32x4_t vP4_147 = GatherMaddLane<1>(vP4_76, vP4_64, vP4_128);
    const uint32x4_t vP4_149 = GatherMaddLane<1>(vP4_82, vP4_68, vP4_126);
    const uint32x4_t vP4_150 = GatherMaddLane<1>(vP4_82, vP4_70, vP4_136);
    const uint32x4_t vP4_151 = GatherMaddLane<1>(vP4_82, vP4_57, vP4_137);
    const uint32x4_t vP4_152 = GatherMaddLane<2>(vP4_78, vP4_63, vP4_145);
    const uint32x4_t vP4_153 = GatherMaddLane<2>(vP4_78, vP4_64, vP4_147);
    const uint32x4_t vP4_154 = GatherMaddLane<2>(vP4_123, vP4_57, vP4_151);
    GatherSt(base, gP4_106 + r10, vP4_152);
    const uint32x4_t vP4_155 = GatherMaddLane<2>(vP4_123, vP4_66, vP4_144);
    GatherSt(base, gP4_106 + r11, vP4_153);
    const uint32x4_t vP4_156 = GatherMaddLane<2>(vP4_123, vP4_68, vP4_149);
    const uint32x4_t vP4_157 = GatherMaddLane<2>(vP4_123, vP4_70, vP4_150);
    GatherSt(base, gP4_27 + r30, vP4_154);
    GatherSt(base, gP4_124 + r9, vP4_155);
    GatherSt(base, gP4_124 + r10, vP4_156);
    GatherSt(base, gP4_124 + r11, vP4_157);
    r8 = gP4_13;
  }
}

void Gather83442200(PPCContext& ctx, uint8_t* base) {
  const GatherHeader g = GatherRead(ctx, base);
  if (!g.copied) {
    const PPCRegister sp = ctx.r1;
    GatherStore32(base, sp.u32 - 192, sp.u32);
    ctx.r1.u32 = sp.u32 - 192;
    ctx.r3.u64 = g.out;
    ctx.r4.u64 = g.source;
    ctx.r5.u64 = g.bytes;
    ctx.lr = 0x8344224C;
    sub_8378DEF8(ctx, base);
    ctx.r1 = sp;
  }
  const uint32_t n0 = uint32_t(int32_t(Load16(base, g.lists) + 3u) >> 2);
  const uint32_t n1 = uint32_t(int32_t(Load16(base, g.lists + 2) + 3u) >> 2);
  const uint32_t n2 = uint32_t(int32_t(Load16(base, g.lists + 4) + 3u) >> 2);
  uint32_t r11 = GatherTranslations(base, g.lists + 16, n0, g.poses, g.out);
  r11 = GatherRotations(base, r11, n1, g.poses, g.out);
  GatherScales(base, r11 - 2, n2, g.poses, g.out);
  if (!g.skip) {
    GatherSt(base, g.world, GatherLd(base, g.out));
    const uint32x4_t a = GatherLd(base, g.out + 16), b = GatherLd(base, g.out + 32), c = GatherLd(base, g.out + 48);
    GatherSt(base, g.world + 16, a);
    GatherSt(base, g.world + 32, b);
    GatherSt(base, g.world + 48, c);
    const uint32_t n4 = (g.pairs + 7u) >> 3;
    GatherHierarchy(base, g.parents - 2, n4, g.out, g.world);
  }
  ctx.r3.u64 = 1;
}

#endif

#if defined(__aarch64__)

bool GatherRegions(const PPCContext& ctx, uint8_t* base, uint32_t& a0, uint32_t& n0, uint32_t& a1, uint32_t& n1,
                   uint32_t& a2, uint32_t& n2) {
  const GatherHeader g = GatherRead(ctx, base);
  const uint32_t entries = 4u * ((uint32_t(Load16(base, g.lists)) + 3u) >> 2) +
                           4u * ((uint32_t(Load16(base, g.lists + 2)) + 3u) >> 2) +
                           4u * ((uint32_t(Load16(base, g.lists + 4)) + 3u) >> 2);
  const uint32_t pairs = 4u * ((g.pairs + 7u) >> 3);
  if (pairs > 65536u || g.bytes > (1u << 20)) return false;
  if (!g.copied) {
    const uint64_t lo = g.out, hi = uint64_t(g.out) + g.bytes;
    if ((g.lists < hi && uint64_t(g.lists) + 16u + 4u * entries > lo) ||
        (g.parents < hi && uint64_t(g.parents) + 4u * pairs > lo))
      return false;
  }
  uint32_t top = 0;
  for (uint32_t i = 0; i < entries; ++i) top = std::max<uint32_t>(top, Load16(base, g.lists + 16 + 4 * i + 2));
  uint32_t child = 0;
  for (uint32_t i = 0; i < (g.skip ? 0u : pairs); ++i) child = std::max<uint32_t>(child, Load16(base, g.parents + 4 * i));
  a0 = g.out;
  n0 = g.copied ? 0u : g.bytes;
  a1 = g.out & ~15u;
  n1 = entries ? 64u * top + 64u : 0u;
  a2 = g.world & ~15u;
  n2 = g.skip ? 0u : 64u * child + 64u;
  return n1 <= (1u << 20) && n2 <= (1u << 20) && Flat(a0, n0) && Flat(a1, n1) && Flat(a2, n2);
}

#endif

}  // namespace

REX_HOOK_RAW(sub_83442200) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_gather))) {
    if (CheckNow()) [[unlikely]] {
      uint32_t a0 = 0, n0 = 0, a1 = 0, n1 = 0, a2 = 0, n2 = 0;
      if (GatherRegions(ctx, base, a0, n0, a1, n1, a2, n2)) {
        Differential(g_gather, ctx, base, __imp__sub_83442200, {{a0, n0}, {a1, n1}, {a2, n2}}, SameResult,
                     Gather83442200, true);
        return;
      }
    }
    Gather83442200(ctx, base);
    return;
  }
#endif
  __imp__sub_83442200(ctx, base);
}

namespace {

#if defined(__aarch64__)

inline simde__m128 PowSel(simde__m128 a, simde__m128 b, simde__m128 m) {
  return simde_mm_castsi128_ps(simde_mm_or_si128(simde_mm_andnot_si128(simde_mm_castps_si128(m), simde_mm_castps_si128(a)),
                                                 simde_mm_and_si128(simde_mm_castps_si128(m), simde_mm_castps_si128(b))));
}

inline simde__m128 PowExp2(simde__m128 x) {
  simde__m128 n = simde_mm_round_ps(x, SIMDE_MM_FROUND_TO_NEG_INF | SIMDE_MM_FROUND_NO_EXC);
  simde__m128 f = simde_mm_sub_ps(x, n);
  simde__m128 p = simde_mm_set1_ps(1.8775767e-3f);
  p = NrFmaS(p, f, simde_mm_set1_ps(8.9893397e-3f));
  p = NrFmaS(p, f, simde_mm_set1_ps(5.5826318e-2f));
  p = NrFmaS(p, f, simde_mm_set1_ps(2.4015361e-1f));
  p = NrFmaS(p, f, simde_mm_set1_ps(6.9315308e-1f));
  p = NrFmaS(p, f, simde_mm_set1_ps(1.0f));
  simde__m128i exp_bits = simde_mm_slli_epi32(simde_mm_add_epi32(simde_mm_cvttps_epi32(n), simde_mm_set1_epi32(127)), 23);
  simde__m128 r = simde_mm_mul_ps(p, simde_mm_castsi128_ps(exp_bits));
  r = simde_mm_andnot_ps(simde_mm_cmplt_ps(x, simde_mm_set1_ps(-126.0f)), r);
  r = simde_mm_blendv_ps(r, simde_mm_castsi128_ps(simde_mm_set1_epi32(0x7F800000)),
                         simde_mm_cmpge_ps(x, simde_mm_set1_ps(128.0f)));
  return simde_mm_blendv_ps(r, x, simde_mm_cmpunord_ps(x, x));
}

void Pow822F4E48(PPCContext& ctx, uint8_t* base) {
  const float fx = float(ctx.f1.f64), fy = float(ctx.f2.f64);
  uint32_t xb, yb;
  std::memcpy(&xb, &fx, 4);
  std::memcpy(&yb, &fy, 4);
  BoundStore32(base, ctx.r1.u32 + 28, yb);
  BoundStore32(base, ctx.r1.u32 + 20, xb);
  ctx.fpscr.enableFlushMode();
  const simde__m128 x = simde_mm_castsi128_ps(simde_mm_set1_epi32(int(xb)));
  const simde__m128 y = simde_mm_castsi128_ps(simde_mm_set1_epi32(int(yb)));
  const simde__m128 zero = simde_mm_setzero_ps();
  const simde__m128 sign = simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000u)));
  const simde__m128 x_zero = simde_mm_cmpeq_ps(x, zero);
  const simde__m128 ax = simde_mm_andnot_ps(sign, x);
  const simde__m128i yi = rex::ppc::simde_mm_vctsxs(y);
  const simde__m128 yt = simde_mm_round_ps(y, SIMDE_MM_FROUND_TO_ZERO | SIMDE_MM_FROUND_NO_EXC);
  const simde__m128 xs = simde_mm_and_ps(x, sign);
  const simde__m128 y_neg = simde_mm_cmpgt_ps(zero, y);
  const simde__m128 y_zero = simde_mm_cmpeq_ps(y, zero);
  const simde__m128 l = simde_mm_set1_ps(VlogefpEst(simde_mm_cvtss_f32(ax)));
  const simde__m128 x_neg = simde_mm_cmpgt_ps(zero, x);
  const simde__m128 qnan = simde_mm_castsi128_ps(simde_mm_set1_epi32(0x7FC00000));
  const simde__m128i odd = simde_mm_and_si128(yi, simde_mm_set1_epi32(1));
  const simde__m128 y_int = simde_mm_cmpeq_ps(y, yt);
  const simde__m128 zero_case = simde_mm_andnot_ps(y_neg, x_zero);
  const simde__m128 trivial = simde_mm_or_ps(x_zero, y_zero);
  const simde__m128 e = simde_mm_mul_ps(l, y);
  const simde__m128 odd_sign = simde_mm_and_ps(xs, simde_mm_castsi128_ps(simde_mm_slli_epi32(odd, 31)));
  const simde__m128 bad = simde_mm_andnot_ps(y_int, x_neg);
  const simde__m128 p = PowExp2(e);
  const simde__m128 special0 = PowSel(qnan, odd_sign, zero_case);
  const simde__m128 special = PowSel(special0, simde_mm_set1_ps(1.0f), y_zero);
  const simde__m128 r = PowSel(simde_mm_or_ps(p, odd_sign), special, simde_mm_or_ps(bad, trivial));
  ctx.f1.f64 = double(simde_mm_cvtss_f32(r));
}

bool PowSame(const PPCContext& a, const PPCContext& b) {
  const uint64_t x = a.f1.u64, y = b.f1.u64;
  const bool nan = (x & 0x7FF0000000000000ull) == 0x7FF0000000000000ull && (x & 0xFFFFFFFFFFFFFull) &&
                   (y & 0x7FF0000000000000ull) == 0x7FF0000000000000ull && (y & 0xFFFFFFFFFFFFFull);
  return a.r1.u64 == b.r1.u64 && (x == y || nan);
}

#endif

}  // namespace

REX_HOOK_RAW(sub_822F4E48) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_pow)) && !(ctx.r1.u32 & 15)) {
    if (CheckNow()) [[unlikely]] {
      Differential(g_pow, ctx, base, __imp__sub_822F4E48, {{ctx.r1.u32 + 20, 12}}, PowSame, Pow822F4E48);
      return;
    }
    Pow822F4E48(ctx, base);
    return;
  }
#endif
  __imp__sub_822F4E48(ctx, base);
}

namespace {

constexpr uint32_t kLzxStateSize = 12288;
constexpr uint32_t kLzxSlack = 512;
constexpr uint32_t kLzxWrittenState = 11964;
constexpr uint32_t kLzxWrittenTail = 288;

struct LzxBits {
  uint32_t buf;
  int8_t count;
  const uint8_t* in;

  void Drop(uint32_t n) {
    count = int8_t(count - int32_t(n));
    buf = n & 0x20 ? 0 : buf << (n & 0x1F);
    if (count > 0) return;
    const uint32_t word = uint32_t(in[0]) | uint32_t(in[1]) << 8;
    const uint32_t shift = uint32_t(-int32_t(count)) & 0xFF;
    in += 2;
    buf |= shift & 0x20 ? 0 : word << (shift & 0x1F);
    count = int8_t(count + 16);
  }
};

inline uint32_t LzxTop(uint32_t buf, uint32_t n) {
  const uint32_t shift = (32 - n) & 0xFF;
  return shift & 0x20 ? 0 : buf >> (shift & 0x1F);
}

inline int32_t LzxEntry(const uint8_t* s, uint32_t off) {
  uint16_t v;
  std::memcpy(&v, s + off, 2);
  return int16_t(__builtin_bswap16(v));
}

inline int32_t LzxDecode(const uint8_t* s, uint32_t buf, uint32_t table, uint32_t bits, uint32_t tree) {
  int32_t sym = LzxEntry(s, table + ((buf >> (32 - bits)) << 1));
  for (uint32_t m = 1u << (31 - bits); sym < 0; m >>= 1)
    sym = LzxEntry(s, tree + (uint32_t((buf & m ? 1 : 0) - 2 * sym) << 1));
  return sym;
}

inline void LzxStore32(uint8_t* s, uint32_t off, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(s + off, &v, 4);
}

template <uint32_t N>
inline void LzxMove(uint8_t* dst, const uint8_t* src) {
  uint8_t chunk[N];
  std::memcpy(chunk, src, N);
  std::memcpy(dst, chunk, N);
}

inline void LzxCopyBehind(uint8_t* dst, const uint8_t* src, uint32_t len) {
  if (len >= 16) {
    for (uint32_t i = 0; i + 16 <= len; i += 16) LzxMove<16>(dst + i, src + i);
    LzxMove<16>(dst + len - 16, src + len - 16);
  } else if (len >= 8) {
    LzxMove<8>(dst, src);
    LzxMove<8>(dst + len - 8, src + len - 8);
  } else if (len >= 4) {
    LzxMove<4>(dst, src);
    LzxMove<4>(dst + len - 4, src + len - 4);
  } else {
    LzxMove<2>(dst, src);
    dst[len - 1] = src[len - 1];
  }
}

inline void LzxCopy(uint8_t* dst, const uint8_t* src, uint32_t len, uint32_t dist, bool behind) {
  if (behind && dist >= 16) {
    LzxCopyBehind(dst, src, len);
    return;
  }
  if (dist >= len) {
    std::memmove(dst, src, len);
    return;
  }
  for (uint32_t i = 0; i < len; ++i) dst[i] = src[i];
}

bool LzxRunnable(const PPCContext& ctx, uint8_t* base) {
  const uint32_t st = ctx.r3.u32;
  if (!Flat(st, kLzxStateSize)) return false;
  const uint32_t win = Be32(Host(base, st), 0), mask = Be32(Host(base, st), 8);
  const uint32_t in = Be32(Host(base, st), 11012), in_end = Be32(Host(base, st), 11016);
  const uint64_t reach = std::max<uint64_t>(uint64_t(mask) + 1, uint64_t(ctx.r4.u32) + ctx.r5.u32) + kLzxSlack;
  return reach <= 0x10000000u && Flat(win, uint32_t(reach)) && in_end - in < 0x10000000u &&
         Flat(in, in_end - in + kLzxSlack);
}

void Lzx837A0D88(PPCContext& ctx, uint8_t* base) {
  const uint32_t st = ctx.r3.u32;
  uint8_t* s = Host(base, st);
  const uint32_t win = Be32(s, 0), mask = Be32(s, 8);
  uint8_t* w = Host(base, win);
  const uint32_t in0 = Be32(s, 11012), in_end = Be32(s, 11016);
  const uint8_t* in_base = Host(base, in0);
  LzxBits bits{Be32(s, 11952), int8_t(s[11956]), in_base};
  uint32_t r0 = Be32(s, 12), r1 = Be32(s, 16), r2 = Be32(s, 20);
  uint64_t pos = ctx.r4.u64;
  const uint64_t end = ctx.r4.u64 + ctx.r5.u64;
  bool failed = false;
  while (int32_t(uint32_t(pos)) < int32_t(uint32_t(end))) {
    const int32_t sym = LzxDecode(s, bits.buf, 24, 10, 3644);
    if (in0 + uint32_t(bits.in - in_base) >= in_end) {
      failed = true;
      break;
    }
    bits.Drop(s[2584 + uint32_t(sym)]);
    const int32_t code = sym - 256;
    if (code < 0) {
      w[uint32_t(pos)] = uint8_t(code);
      ++pos;
      continue;
    }
    uint32_t header = uint32_t(code) & 7;
    if (header == 7) {
      const int32_t extra = LzxDecode(s, bits.buf, 2072, 8, 9020);
      bits.Drop(s[3256 + uint32_t(extra)]);
      header = uint32_t(extra) + 7;
    }
    const int32_t slot = int8_t(code >> 3);
    uint32_t offset;
    if (slot > 2) {
      const uint32_t footer = s[12004 + uint32_t(slot)];
      const uint32_t slot_base = Be32(s, 12056 + 4 * uint32_t(slot));
      if (footer >= 3) {
        const uint32_t verbatim_bits = (footer - 3) & 0xFF;
        uint32_t verbatim = 0;
        if (verbatim_bits) {
          verbatim = LzxTop(bits.buf, verbatim_bits);
          bits.Drop(verbatim_bits);
        }
        const int32_t aligned = int8_t(s[3508 + (bits.buf >> 25)]);
        bits.Drop(s[3636 + uint32_t(aligned)]);
        offset = slot_base + (verbatim << 3) + uint32_t(aligned);
      } else if (footer) {
        const uint32_t verbatim = LzxTop(bits.buf, footer);
        bits.Drop(footer);
        offset = slot_base + verbatim;
      } else {
        offset = slot_base;
      }
      r2 = r1;
      r1 = r0;
    } else if (slot == 0) {
      offset = r0;
    } else if (slot == 1) {
      offset = r1;
      r1 = r0;
    } else {
      offset = r2;
      r2 = r0;
    }
    r0 = offset;
    const uint32_t len = header + 2;
    const uint32_t src = (uint32_t(pos) - offset) & mask;
    LzxCopy(w + uint32_t(pos), w + src, len, uint32_t(pos) - src,
            src < uint32_t(pos));
    pos += len;
  }
  LzxStore32(s, 12, r0);
  LzxStore32(s, 16, r1);
  LzxStore32(s, 20, r2);
  if (failed) {
    ctx.r3.s64 = -1;
    return;
  }
  s[11956] = uint8_t(bits.count);
  LzxStore32(s, 11952, bits.buf);
  LzxStore32(s, 11012, in0 + uint32_t(bits.in - in_base));
  LzxStore32(s, 11960, uint32_t(pos) & mask);
  ctx.r3.u64 = pos - end;
}

struct LzxTiming {
  std::atomic<uint64_t> calls{0}, bytes{0}, ns{0};
};

LzxTiming g_lzx_native, g_lzx_original, g_lzx_stream, g_zstd_stream;
std::mutex g_lzx_report_mutex;
Clock::time_point g_lzx_report_at = Clock::now();

void LzxReport() {
  std::unique_lock lock(g_lzx_report_mutex, std::try_to_lock);
  if (!lock.owns_lock()) return;
  const auto now = Clock::now();
  const uint64_t wall = Ns(g_lzx_report_at, now);
  if (wall < 10'000'000'000ull) return;
  g_lzx_report_at = now;
  for (auto [name, t] : {std::pair{"native", &g_lzx_native}, std::pair{"original", &g_lzx_original},
                         std::pair{"stream", &g_lzx_stream}, std::pair{"zstd", &g_zstd_stream}}) {
    const uint64_t calls = t->calls.exchange(0, std::memory_order_relaxed);
    const uint64_t bytes = t->bytes.exchange(0, std::memory_order_relaxed);
    const uint64_t ns = t->ns.exchange(0, std::memory_order_relaxed);
    if (!calls) continue;
    REXLOG_INFO("[lzx] {}: {} calls, {} bytes, {:.0f} ns/call, {:.3f} ns/byte, {:.2f}% of one core", name, calls,
                bytes, double(ns) / calls, bytes ? double(ns) / bytes : 0.0, 100.0 * double(ns) / double(wall));
  }
}

thread_local uint32_t t_lzx_tick = 0;

inline bool LzxCheckNow() {
  const int32_t every = REXCVAR_GET(gtav_nr_lzx_check);
  return every > 0 && ++t_lzx_tick % uint32_t(every) == 0 &&
         Clock::now() - g_started >= std::chrono::seconds(REXCVAR_GET(gtav_nr_check_delay));
}

bool LzxRun(PPCContext& ctx, uint8_t* base) {
  if (Enabled(REXCVAR_GET(gtav_nr_lzx)) && LzxRunnable(ctx, base)) {
    if (LzxCheckNow()) [[unlikely]] {
      const uint32_t st = ctx.r3.u32, win = Be32(Host(base, st), 0);
      Differential(g_lzx, ctx, base, __imp__sub_837A0D88,
                   {{st, kLzxWrittenState}, {win + ctx.r4.u32, ctx.r5.u32 + kLzxWrittenTail}}, SameResult, Lzx837A0D88);
      return false;
    }
    Lzx837A0D88(ctx, base);
    return true;
  }
  __imp__sub_837A0D88(ctx, base);
  return true;
}

}  // namespace

REX_HOOK_RAW(sub_837A0D88) {
  if (!REXCVAR_GET(gtav_nr_lzx_stats)) {
    LzxRun(ctx, base);
    return;
  }
  const uint32_t bytes = ctx.r5.u32;
  const bool native = Enabled(REXCVAR_GET(gtav_nr_lzx));
  const auto t0 = Clock::now();
  if (!LzxRun(ctx, base)) return;
  LzxTiming& t = native ? g_lzx_native : g_lzx_original;
  t.ns.fetch_add(Ns(t0, Clock::now()), std::memory_order_relaxed);
  t.calls.fetch_add(1, std::memory_order_relaxed);
  t.bytes.fetch_add(bytes, std::memory_order_relaxed);
  LzxReport();
}

namespace {

constexpr uint8_t kZstdMagic[4] = {0x28, 0xB5, 0x2F, 0xFD};
constexpr int kZstdWindowLog = 17;
constexpr size_t kZstdIdle = 8;
constexpr int32_t kXMemFailed = int32_t(0x80004005u);

struct ZstdStream {
  ZSTD_DCtx* dctx = nullptr;
  bool done = false;
};

std::mutex g_zstd_mutex;
std::unordered_map<uint32_t, ZstdStream> g_zstd_streams;
std::vector<ZSTD_DCtx*> g_zstd_idle;

void ZstdRelease(ZSTD_DCtx* dctx) {
  if (!dctx) return;
  if (g_zstd_idle.size() < kZstdIdle) {
    g_zstd_idle.push_back(dctx);
    return;
  }
  ZSTD_freeDCtx(dctx);
}

void ZstdFresh(uint32_t xctx) {
  std::lock_guard lock(g_zstd_mutex);
  ZstdStream& s = g_zstd_streams[xctx];
  ZstdRelease(s.dctx);
  s = {};
}

void ZstdForget(uint32_t xctx) {
  std::lock_guard lock(g_zstd_mutex);
  const auto it = g_zstd_streams.find(xctx);
  if (it == g_zstd_streams.end()) return;
  ZstdRelease(it->second.dctx);
  g_zstd_streams.erase(it);
}

void ZstdFinish(uint32_t xctx, ZSTD_DCtx* dctx) {
  std::lock_guard lock(g_zstd_mutex);
  const auto it = g_zstd_streams.find(xctx);
  if (it == g_zstd_streams.end() || it->second.dctx != dctx) return;
  ZstdRelease(dctx);
  it->second = {nullptr, true};
}

bool ZstdStarts(uint8_t* base, uint32_t src) {
  for (uint32_t i = 0; i < 4; ++i)
    if (*Host(base, src + i) != kZstdMagic[i]) return false;
  return true;
}

std::optional<ZstdStream> ZstdFind(uint8_t* base, uint32_t xctx, uint32_t src, uint32_t avail) {
  std::lock_guard lock(g_zstd_mutex);
  const auto it = g_zstd_streams.find(xctx);
  if (it == g_zstd_streams.end()) {
    static uint32_t logged = 0;
    if (avail >= 4 && ZstdStarts(base, src) && logged++ < 16)
      REXLOG_ERROR("[zstd] stream of an unknown context {:08X}: {} bytes go to the LZX decoder", xctx, avail);
    return {};
  }
  ZstdStream& s = it->second;
  if (s.dctx || s.done) return s;
  if (avail < 4) return {};
  if (!ZstdStarts(base, src)) {
    g_zstd_streams.erase(it);
    return {};
  }
  if (g_zstd_idle.empty()) {
    s.dctx = ZSTD_createDCtx();
    ZSTD_DCtx_setParameter(s.dctx, ZSTD_d_windowLogMax, kZstdWindowLog);
  } else {
    s.dctx = g_zstd_idle.back();
    g_zstd_idle.pop_back();
    ZSTD_DCtx_reset(s.dctx, ZSTD_reset_session_only);
  }
  return s;
}

uint32_t FlatSpan(uint32_t a, uint32_t n) {
  return Flat(a, n) ? n : 0xE0000000u - a;
}

int32_t ZstdDecode(uint8_t* base, uint32_t xctx, ZSTD_DCtx* dctx, uint32_t dst, uint32_t& produced, uint32_t src,
                   uint32_t& consumed) {
  const uint32_t room = produced, avail = consumed;
  produced = consumed = 0;
  while (true) {
    ZSTD_outBuffer out{Host(base, dst + produced), FlatSpan(dst + produced, room - produced), 0};
    ZSTD_inBuffer in{Host(base, src + consumed), FlatSpan(src + consumed, avail - consumed), 0};
    const size_t left = ZSTD_decompressStream(dctx, &out, &in);
    if (ZSTD_isError(left)) {
      REXLOG_ERROR("[zstd] archive stream of context {:08X}: {}", xctx, ZSTD_getErrorName(left));
      return kXMemFailed;
    }
    MarkCards(base, dst + produced, uint32_t(out.pos));
    produced += uint32_t(out.pos);
    consumed += uint32_t(in.pos);
    if (!left) {
      static uint32_t logged_rest = 0;
      if (consumed < avail && logged_rest++ < 16)
        REXLOG_ERROR("[zstd] context {:08X}: the frame ended with {} of {} bytes in still unread", xctx, avail - consumed,
                     avail);
      ZstdFinish(xctx, dctx);
      return 0;
    }
    if (!out.pos && !in.pos) {
      static uint32_t logged_stall = 0;
      if (consumed < avail && produced < room && logged_stall++ < 16)
        REXLOG_ERROR("[zstd] context {:08X}: no progress with {} bytes in and room for {} (asks for {} more)", xctx,
                     avail - consumed, room - produced, left);
      return 0;
    }
  }
}

bool XMemStream(PPCContext& ctx, uint8_t* base) {
  const uint32_t xctx = ctx.r3.u32, dst = ctx.r4.u32, dst_size = ctx.r5.u32, src = ctx.r6.u32, src_size = ctx.r7.u32;
  uint32_t produced = Be32(Host(base, dst_size), 0), consumed = Be32(Host(base, src_size), 0);
  const std::optional<ZstdStream> s = ZstdFind(base, xctx, src, consumed);
  if (!s) {
    __imp__sub_8378FB80(ctx, base);
    return false;
  }
  if (s->done) {
    static uint32_t logged = 0;
    if (consumed && logged++ < 16)
      REXLOG_ERROR("[zstd] context {:08X} called again after its frame ended, with {} bytes in and room for {}", xctx,
                   consumed, produced);
    produced = consumed = 0;
    ctx.r3.u64 = 0;
  } else {
    ctx.r3.s64 = ZstdDecode(base, xctx, s->dctx, dst, produced, src, consumed);
  }
  LzxStore32(Host(base, dst_size), 0, produced);
  LzxStore32(Host(base, src_size), 0, consumed);
  return true;
}

}  // namespace

REX_HOOK_RAW(sub_8378FB80) {
  if (!REXCVAR_GET(gtav_nr_lzx_stats)) {
    XMemStream(ctx, base);
    return;
  }
  const uint32_t dst_size = ctx.r5.u32;
  const auto t0 = Clock::now();
  LzxTiming& t = XMemStream(ctx, base) ? g_zstd_stream : g_lzx_stream;
  t.ns.fetch_add(Ns(t0, Clock::now()), std::memory_order_relaxed);
  t.calls.fetch_add(1, std::memory_order_relaxed);
  t.bytes.fetch_add(Be32(Host(base, dst_size), 0), std::memory_order_relaxed);
  LzxReport();
}

REX_HOOK_RAW(sub_8378FB58) {
  const uint32_t xctx = ctx.r3.u32;
  __imp__sub_8378FB58(ctx, base);
  ZstdFresh(xctx);
}

REX_HOOK_RAW(sub_8378FBA8) {
  const uint32_t buffer = ctx.r6.u32;
  __imp__sub_8378FBA8(ctx, base);
  ZstdFresh(buffer);
}

REX_HOOK_RAW(sub_8378FC28) {
  const uint32_t out = ctx.r6.u32;
  __imp__sub_8378FC28(ctx, base);
  if (ctx.r3.s32 >= 0) ZstdFresh(Be32(Host(base, out), 0));
}

REX_HOOK_RAW(sub_8378FBD8) {
  ZstdForget(ctx.r3.u32);
  __imp__sub_8378FBD8(ctx, base);
}

namespace {

#if defined(__aarch64__)

struct MatQuatConsts {
  uint8x16_t p1590, p15A0, p15B0, p15C0, p15D0, p15E0, p15F0, p1600;
  uint8x16_t stack_word;
};

inline uint8x16_t PermIndex(const uint8_t* p) {
  const uint8x16_t half_reversed = vrev64q_u8(vld1q_u8(p));
  const uint8x16_t reversed = vextq_u8(half_reversed, half_reversed, 8);
  return veorq_u8(vandq_u8(reversed, vdupq_n_u8(31)), vdupq_n_u8(15));
}

MatQuatConsts MatQuatLoad(uint8_t* base) {
  return {PermIndex(Host(base, 0x82001590u)), PermIndex(Host(base, 0x820015A0u)), PermIndex(Host(base, 0x820015B0u)),
          PermIndex(Host(base, 0x820015C0u)), PermIndex(Host(base, 0x820015D0u)), PermIndex(Host(base, 0x820015E0u)),
          PermIndex(Host(base, 0x820015F0u)), PermIndex(Host(base, 0x82001600u)), vld1q_u8(Host(base, 0x820015B0u))};
}

inline float32x4_t PermF(float32x4_t a, float32x4_t b, uint8x16_t index) {
  return vreinterpretq_f32_u8(vqtbl2q_u8(uint8x16x2_t{{vreinterpretq_u8_f32(a), vreinterpretq_u8_f32(b)}}, index));
}

struct MatQuatValues {
  float32x4_t qw, result, lengths, dif53, row_w, row_z, row_x, qx, pick_xy, qz, pick_xyz;
};

inline MatQuatValues MatQuatCompute(const MatQuatConsts& k, float32x4_t a, float32x4_t b, float32x4_t c) {
  const float32x4_t zero = vdupq_n_f32(0.0f), one = vdupq_n_f32(1.0f), half = vdupq_n_f32(0.5f);
  const float32x4_t ab0 = vcopyq_laneq_f32(a, 3, b, 3), ab1 = vcopyq_laneq_f32(a, 2, b, 2),
                    ab2 = vcopyq_laneq_f32(a, 1, b, 1);
  const float32x4_t a0 = vdupq_laneq_f32(a, 3), b1 = vdupq_laneq_f32(b, 2), c2 = vdupq_laneq_f32(c, 1);
  const float32x4_t p58 = PermF(ab1, c, k.p15A0), p57 = PermF(ab1, c, k.p1590), p55 = PermF(ab0, c, k.p15D0),
                    p53 = PermF(ab2, c, k.p15C0), p46 = PermF(ab1, c, k.p15B0);
  const float32x4_t sum57 = vaddq_f32(p57, p58), dif57 = vsubq_f32(p57, p58);
  const float32x4_t dif53 = vsubq_f32(p53, p55), sum53 = vaddq_f32(p53, p55);
  const uint32x4_t b1_over_a0 = vcgtq_f32(b1, a0);
  const uint32x4_t c2_largest = vandq_u32(vcgtq_f32(c2, a0), vcgtq_f32(c2, b1));
  const float32x4_t diag = vaddq_f32(sum57, p46), off = vsubq_f32(dif57, p46);
  const float32x4_t q8 = PermF(sum53, dif53, k.p15F0), q7 = PermF(sum53, dif53, k.p1600),
                    q0 = PermF(sum53, dif53, k.p15E0);
  const uint32x4_t trace_positive = vcgtq_f32(vdupq_laneq_f32(diag, 3), zero);
  const float32x4_t lengths = vaddq_f32(vcopyq_laneq_f32(off, 0, diag, 0), one);
  const float32x4_t estimate =
      simde__m128_to_neon_f32(VrsqrtefpEst(simde__m128_from_neon_f32(lengths)));
  const float32x4_t correction =
      NrFnms(half, vmulq_f32(lengths, vmulq_f32(estimate, estimate)), half);
  const float32x4_t scale = vmulq_f32(NrFma(estimate, correction, estimate), half);
  MatQuatValues o;
  o.lengths = lengths;
  o.dif53 = dif53;
  const float32x4_t row_y = vcopyq_laneq_f32(q8, 2, lengths, 2);
  o.row_z = vcopyq_laneq_f32(q7, 1, lengths, 1);
  o.row_w = vcopyq_laneq_f32(dif53, 0, lengths, 0);
  o.row_x = vcopyq_laneq_f32(q0, 3, lengths, 3);
  const float32x4_t qy = vmulq_laneq_f32(row_y, scale, 2);
  o.qx = vmulq_laneq_f32(o.row_x, scale, 3);
  o.qz = vmulq_laneq_f32(o.row_z, scale, 1);
  o.qw = vmulq_laneq_f32(o.row_w, scale, 0);
  o.pick_xy = vbslq_f32(b1_over_a0, qy, o.qx);
  o.pick_xyz = vbslq_f32(c2_largest, o.qz, o.pick_xy);
  o.result = vbslq_f32(trace_positive, o.qw, o.pick_xyz);
  return o;
}

const MatQuatConsts& MatQuatTables(uint8_t* base) {
  static const MatQuatConsts k = MatQuatLoad(base);
  return k;
}

inline uint64_t MatQuat8221E350(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const MatQuatConsts& k = MatQuatTables(base);
  const MatQuatValues o =
      MatQuatCompute(k, vld1q_f32(ctx.v1.f32), vld1q_f32(ctx.v2.f32), vld1q_f32(ctx.v3.f32));
  const uint32_t stack = (ctx.r1.u32 - 16) & ~15u;
  vst1q_u8(Host(base, stack), k.stack_word);
  MarkCards(base, stack, 16);
  vst1q_f32(ctx.v0.f32, o.qw);
  vst1q_f32(ctx.v1.f32, o.result);
  vst1q_u32(ctx.v2.u32, vsetq_lane_u32(~0u, vdupq_n_u32(0), 0));
  vst1q_f32(ctx.v3.f32, o.lengths);
  vst1q_f32(ctx.v4.f32, o.lengths);
  vst1q_f32(ctx.v5.f32, o.dif53);
  vst1q_f32(ctx.v6.f32, o.lengths);
  vst1q_f32(ctx.v7.f32, o.row_w);
  vst1q_f32(ctx.v8.f32, o.row_z);
  vst1q_f32(ctx.v9.f32, o.row_x);
  vst1q_f32(ctx.v10.f32, o.qx);
  vst1q_f32(ctx.v11.f32, o.pick_xy);
  vst1q_f32(ctx.v12.f32, o.qz);
  vst1q_f32(ctx.v13.f32, o.pick_xyz);
  constexpr int64_t kConstants = -2113929216;
  ctx.r5.s64 = kConstants + 5632;
  ctx.r6.s64 = kConstants + 5616;
  ctx.r7.s64 = kConstants;
  ctx.r8.s64 = kConstants;
  ctx.r9.s64 = kConstants + 5568;
  return uint64_t(kConstants + 5600);
}

void MatQuatOriginal(PPCContext& ctx, uint8_t* base) { __imp__sub_8221E350(ctx, base); }

void MatQuatNative(PPCContext& ctx, uint8_t* base) { ctx.r3.u64 = MatQuat8221E350(ctx, base); }

bool MatQuatSame(const PPCContext& a, const PPCContext& b) {
  if (a.r1.u64 != b.r1.u64 || a.r3.u64 != b.r3.u64 || a.r5.u64 != b.r5.u64 || a.r6.u64 != b.r6.u64 ||
      a.r7.u64 != b.r7.u64 || a.r8.u64 != b.r8.u64 || a.r9.u64 != b.r9.u64)
    return false;
  const PPCVRegister* va[] = {&a.v0, &a.v1, &a.v2, &a.v3, &a.v4,  &a.v5,  &a.v6,
                              &a.v7, &a.v8, &a.v9, &a.v10, &a.v11, &a.v12, &a.v13};
  const PPCVRegister* vb[] = {&b.v0, &b.v1, &b.v2, &b.v3, &b.v4,  &b.v5,  &b.v6,
                              &b.v7, &b.v8, &b.v9, &b.v10, &b.v11, &b.v12, &b.v13};
  for (size_t i = 0; i < std::size(va); ++i)
    if (std::memcmp(va[i]->u8, vb[i]->u8, 16) != 0) return false;
  return true;
}

inline float32x4_t Rev4(float32x4_t v) {
  const float32x4_t r = vrev64q_f32(v);
  return vextq_f32(r, r, 2);
}

inline float32x4_t Dot3(float32x4_t a, float32x4_t b) {
  return vdupq_n_f32(vaddvq_f32(vsetq_lane_f32(0.0f, vmulq_f32(a, b), 3)));
}

inline float32x4_t Dot4(float32x4_t a, float32x4_t b) { return vdupq_n_f32(vaddvq_f32(vmulq_f32(a, b))); }

inline float32x4_t RsqrtNewton(float32x4_t x) {
  const float32x4_t half = vdupq_n_f32(0.5f);
  const float32x4_t e = simde__m128_to_neon_f32(VrsqrtefpEst(simde__m128_from_neon_f32(x)));
  const float32x4_t n = NrFnms(half, vmulq_f32(x, vmulq_f32(e, e)), half);
  return NrFma(e, n, e);
}

struct AnimColumns {
  float32x4_t c0, c1, c2;
};

inline AnimColumns Columns(float32x4_t r0, float32x4_t r1, float32x4_t r2) {
  const float32x4_t zero = vdupq_n_f32(0.0f);
  const float32x4_t lo02 = vzip1q_f32(r0, r2), lo1 = vzip1q_f32(r1, zero);
  const float32x4_t hi02 = vzip2q_f32(r0, r2), hi1 = vzip2q_f32(r1, zero);
  return {vzip1q_f32(lo02, lo1), vzip2q_f32(lo02, lo1), vzip1q_f32(hi02, hi1)};
}

void AnimLocal(uint8_t* base, uint32_t first, uint32_t count, uint32_t parents) {
  const uint32_t second = first + count * 64;
  for (uint32_t i = count - 1; i >= 1; --i) {
    __builtin_prefetch(Host(base, second + (i - 4) * 64));
    __builtin_prefetch(Host(base, first + (i - 4) * 64));
    const uint32_t child = second + i * 64, parent = second + (uint32_t(Load16(base, parents + 2 * i)) << 6);
    const float32x4_t c0 = LoadV(base, child), c1 = LoadV(base, child + 16), c2 = LoadV(base, child + 32),
                      c3 = LoadV(base, child + 48);
    const float32x4_t p0 = LoadV(base, parent), p1 = LoadV(base, parent + 16), p2 = LoadV(base, parent + 32),
                      p3 = LoadV(base, parent + 48);
    const float32x4_t t = vsubq_f32(c3, p3);
    const uint32_t local = first + i * 64;
    StoreV(base, local, vzip1q_f32(vzip1q_f32(Dot3(p0, c0), Dot3(p2, c0)), Dot3(p1, c0)));
    StoreV(base, local + 16, vzip1q_f32(vzip1q_f32(Dot3(p0, c1), Dot3(p2, c1)), Dot3(p1, c1)));
    StoreV(base, local + 32, vzip1q_f32(vzip1q_f32(Dot3(p0, c2), Dot3(p2, c2)), Dot3(p1, c2)));
    StoreV(base, local + 48, vzip1q_f32(vzip1q_f32(Dot3(p0, t), Dot3(p2, t)), Dot3(p1, t)));
    MarkCards(base, local, 64);
  }
}

float32x4_t AnimRotation(const MatQuatConsts& k, uint8_t* base, uint32_t m) {
  const float32x4_t r0 = LoadV(base, m), r1 = LoadV(base, m + 16), r2 = LoadV(base, m + 32);
  const AnimColumns c = Columns(r0, r1, r2);
  const float32x4_t lengths = MulAdd(c.c2, c.c2, MulAdd(c.c1, c.c1, vmulq_f32(c.c0, c.c0)));
  const float32x4_t inverse = RsqrtNewton(lengths);
  const float32x4_t q = Rev4(MatQuatCompute(k, Rev4(vmulq_laneq_f32(r0, inverse, 0)),
                                            Rev4(vmulq_laneq_f32(r1, inverse, 1)),
                                            Rev4(vmulq_laneq_f32(r2, inverse, 2)))
                                 .result);
  const float32x4_t unit = vmulq_f32(q, RsqrtNewton(Dot4(q, q)));
  const uint32x4_t degenerate = vceqq_f32(Dot3(lengths, lengths), vdupq_n_f32(0.0f));
  return vbslq_f32(degenerate, vreinterpretq_f32_u32(vdupq_n_u32(~0u)), unit);
}

float32x4_t AnimScale(uint8_t* base, uint32_t m, float32x4_t threshold) {
  const AnimColumns c = Columns(LoadV(base, m), LoadV(base, m + 16), LoadV(base, m + 32));
  const float32x4_t lengths = MulAdd(c.c0, c.c0, MulAdd(c.c1, c.c1, vmulq_f32(c.c2, c.c2)));
  const uint32x4_t large = vcgeq_f32(lengths, threshold);
  return vreinterpretq_f32_u32(
      vandq_u32(large, vreinterpretq_u32_f32(vmulq_f32(lengths, RsqrtNewton(lengths)))));
}

void AnimCopy83449860(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t job = ctx.r3.u32;
  const uint32_t out = Load32(base, job), table = Load32(base, job + 4), parents = Load32(base, job + 8),
                 first = Load32(base, job + 12), count = Load32(base, job + 16), fill = Load32(base, job + 60);
  if (!Host(base, job + 20)[0] && int32_t(count - 1) > 0) AnimLocal(base, first, count, parents);
  if (!Host(base, job + 24)[0]) {
    ctx.r3.u64 = out;
    ctx.r4.u64 = 255;
    ctx.r5.u64 = fill;
    sub_8378D940(ctx, base);
  }
  uint32_t entry = table + 16;
  const uint32_t copies = (Load16(base, table) + 3u) >> 2, rotations = (Load16(base, table + 2) + 3u) >> 2,
                 scales = (Load16(base, table + 4) + 3u) >> 2;
  for (uint32_t g = 0; g < copies; ++g, entry += 16)
    for (uint32_t i = 0; i < 4; ++i) {
      const uint32_t src = (first + (uint32_t(Load16(base, entry + 4 * i + 2)) << 6) + 48) & ~15u;
      const uint32_t dst = (out + Load16(base, entry + 4 * i)) & ~15u;
      std::memcpy(Host(base, dst), Host(base, src), 16);
      MarkCards(base, dst, 16);
    }
  const MatQuatConsts& k = MatQuatTables(base);
  for (uint32_t g = 0; g < rotations; ++g, entry += 16)
    for (uint32_t i = 0; i < 4; ++i) {
      const uint32_t dst = out + Load16(base, entry + 4 * i);
      StoreV(base, dst, AnimRotation(k, base, first + (uint32_t(Load16(base, entry + 4 * i + 2)) << 6)));
      MarkCards(base, dst & ~15u, 16);
    }
  const float32x4_t threshold = LoadV(base, 0x82001480u);
  for (uint32_t g = 0; g < scales; ++g, entry += 16)
    for (uint32_t i = 0; i < 4; ++i) {
      const uint32_t dst = out + Load16(base, entry + 4 * i);
      StoreV(base, dst, AnimScale(base, first + (uint32_t(Load16(base, entry + 4 * i + 2)) << 6), threshold));
      MarkCards(base, dst & ~15u, 16);
    }
  ctx.r3.u64 = 1;
}

bool AnimCopyRunnable(uint8_t* base, uint32_t job) {
  if (!Flat(job, 64)) return false;
  const uint32_t out = Load32(base, job), table = Load32(base, job + 4), first = Load32(base, job + 12),
                 count = Load32(base, job + 16);
  return count <= (1u << 16) && Flat(first, count * 128) && Flat(out, 0x10010) && Flat(table, 16) &&
         (out + 0x10010u <= first || first + count * 128 <= out);
}

#endif

}  // namespace

REX_HOOK_RAW(sub_8221E350) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_matquat))) [[likely]] {
    if (CheckNow()) [[unlikely]] {
      Differential(g_matquat, ctx, base, MatQuatOriginal, {{(ctx.r1.u32 - 16) & ~15u, 16}}, MatQuatSame,
                   MatQuatNative);
      return;
    }
    ctx.r3.u64 = MatQuat8221E350(ctx, base);
    return;
  }
#endif
  __imp__sub_8221E350(ctx, base);
}

namespace {

constexpr uint32_t kPublishSpins = 64;

struct PublishStats {
  std::atomic<uint64_t> calls{0}, waits{0}, yields{0}, wait_ns{0};
  std::atomic<int64_t> logged_at{0};
} g_publish;

inline uint32_t GuestWord(uint8_t* base, uint32_t a) { return Be32(Host(base, a), 0); }

inline void SetGuestWord(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(base, a), &v, 4);
}

uint32_t GuestFetchAdd(uint8_t* base, uint32_t a, uint32_t delta) {
  uint32_t* word = reinterpret_cast<uint32_t*>(Host(base, a));
  uint32_t raw = __atomic_load_n(word, __ATOMIC_RELAXED);
  while (!__atomic_compare_exchange_n(word, &raw, __builtin_bswap32(__builtin_bswap32(raw) + delta), true,
                                      __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
  }
  MarkCards(base, a, 4);
  return __builtin_bswap32(raw);
}

void YieldCore() {
#if defined(__SWITCH__)
  svcSleepThread(YieldType_ToAnyThread);
#else
  std::this_thread::yield();
#endif
}

void LogPublish() {
  const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(Clock::now().time_since_epoch()).count();
  int64_t last = g_publish.logged_at.load(std::memory_order_relaxed);
  if (now - last < 10 || !g_publish.logged_at.compare_exchange_strong(last, now)) return;
  REXLOG_INFO("[native-rewrites] traversal publish, 10 s: {} calls, {} waited ({} yields, {:.1f} ms waiting)",
              g_publish.calls.exchange(0), g_publish.waits.exchange(0), g_publish.yields.exchange(0),
              g_publish.wait_ns.exchange(0) / 1e6);
}

uint64_t Publish83587E50(uint8_t* base, uint64_t r3) {
  const uint32_t job = uint32_t(r3);
  if (!GuestWord(base, job + 136)) return r3;
  const uint32_t owner = GuestWord(base, job);
  const uint32_t at = GuestFetchAdd(base, GuestWord(base, owner + 9580), (GuestWord(base, job + 136) << 4) & ~15u);
  const uint32_t count = GuestWord(base, job + 136);
  const uint32_t bytes = (count << 4) & ~15u;
  std::memcpy(Host(base, at), Host(base, GuestWord(base, job + 128)), bytes);
  MarkCards(base, at, bytes);
  const uint32_t index = GuestFetchAdd(base, GuestWord(base, GuestWord(base, job) + 9592), 1);
  const uint32_t entry = GuestWord(base, GuestWord(base, job) + 9588) + index * 8;
  const uint32_t published_count = GuestWord(base, job + 136);
  SetGuestWord(base, entry, at);
  SetGuestWord(base, entry + 4, published_count);
  MarkCards(base, entry, 8);
  std::atomic_thread_fence(std::memory_order_release);
  g_publish.calls.fetch_add(1, std::memory_order_relaxed);
  Clock::time_point waited_from{};
  uint64_t yields = 0;
  for (uint32_t spins = 0;; ++spins) {
    const uint32_t a = GuestWord(base, GuestWord(base, job) + 9596);
    uint32_t* word = reinterpret_cast<uint32_t*>(Host(base, a));
    uint32_t raw = __atomic_load_n(word, __ATOMIC_ACQUIRE);
    if (int32_t(__builtin_bswap32(raw)) == int32_t(index)) {
      if (__atomic_compare_exchange_n(word, &raw, __builtin_bswap32(index + 1), false, __ATOMIC_ACQ_REL,
                                      __ATOMIC_RELAXED)) {
        MarkCards(base, a, 4);
        break;
      }
      continue;
    }
    if (!spins) waited_from = Clock::now();
    if (spins >= kPublishSpins) {
      YieldCore();
      ++yields;
    }
  }
  if (waited_from != Clock::time_point{}) {
    g_publish.waits.fetch_add(1, std::memory_order_relaxed);
    g_publish.yields.fetch_add(yields, std::memory_order_relaxed);
    g_publish.wait_ns.fetch_add(uint64_t(Ns(waited_from, Clock::now())), std::memory_order_relaxed);
  }
  LogPublish();
  return published_count;
}

bool PublishRunnable(uint8_t* base, uint32_t job) {
  if (!Flat(job, 140)) return false;
  const uint32_t owner = GuestWord(base, job), bytes = (GuestWord(base, job + 136) << 4) & ~15u;
  return Flat(owner, 9600) && Flat(GuestWord(base, job + 128), bytes) && bytes <= (1u << 24);
}

}  // namespace

REX_HOOK_RAW(sub_83587E50) {
  if (Enabled(REXCVAR_GET(gtav_nr_publish)) && PublishRunnable(base, ctx.r3.u32)) [[likely]] {
    ctx.r3.u64 = Publish83587E50(base, ctx.r3.u64);
    gtav::NotePublisher();
    return;
  }
  __imp__sub_83587E50(ctx, base);
  gtav::NotePublisher();
}

#if defined(__aarch64__)

namespace {

constexpr uint32_t kScanBitTable = 0x83E2BBD0u;
constexpr uint32_t kScanGlobalFlags = 0x839C9A60u;
constexpr uint32_t kScanKeyScale = 0x82001458u;
constexpr uint32_t kScanKeyBias = 0x820CCE2Cu;

inline void ScanPut32(uint8_t* base, uint32_t a, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(Host(base, a), &v, 4);
}

inline void ScanPut32Card(uint8_t* base, uint32_t a, uint32_t v) {
  ScanPut32(base, a, v);
  MarkCards(base, a, 4);
}

inline float ScanFloat(uint8_t* base, uint32_t a) { return std::bit_cast<float>(Load32(base, a)); }

inline uint32_t ScanShl(uint32_t v, uint32_t s) { return (s & 0x20) ? 0u : v << (s & 0x1F); }

inline uint32x4_t ScanHits(uint8_t* base, uint32_t bits, uint32_t mask) {
  return vtstq_u32(vld1q_u32(reinterpret_cast<const uint32_t*>(Host(base, mask & ~15u))),
                   vld1q_u32(reinterpret_cast<const uint32_t*>(Host(base, bits & ~15u))));
}

inline bool ScanAllSet(uint32x4_t hits, uint32x4_t keep) { return vminvq_u32(vorrq_u32(hits, keep)) == 0xFFFFFFFFu; }

inline simde__m128 ScanGuestPs(uint8_t* base, uint32_t a) {
  return simde_mm_castsi128_ps(
      simde_mm_shuffle_epi8(simde_mm_loadu_si128(reinterpret_cast<const simde__m128i*>(Host(base, a & ~15u))),
                            simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(VectorMaskL))));
}

inline void ScanPutGuestPs(uint8_t* base, uint32_t a, simde__m128 v) {
  simde_mm_storeu_si128(reinterpret_cast<simde__m128i*>(Host(base, a & ~15u)),
                        simde_mm_shuffle_epi8(simde_mm_castps_si128(v),
                                              simde_mm_load_si128(reinterpret_cast<const simde__m128i*>(VectorMaskL))));
}

bool ScanTooFar(PPCContext& ctx, uint8_t* base, uint32_t phase, uint32_t entity, uint32_t scratch) {
  ctx.fpscr.enableFlushMode();
  const simde__m128 d = simde_mm_sub_ps(ScanGuestPs(base, entity + 16), ScanGuestPs(base, phase + 224));
  ScanPutGuestPs(base, scratch, simde_mm_dp_ps(d, d, 0xEF));
  ctx.fpscr.disableFlushModeUnconditional();
  const double dist = double(ScanFloat(base, scratch));
  const uint16_t kind = Load16(base, entity + 6);
  const double limit = double(ScanFloat(base, phase + (kind == 1 ? 332u : kind == 4 ? 336u : 340u)));
  return dist > limit;
}

template <auto Fn, typename... Args>
uint64_t CallGuest(PPCContext& ctx, uint8_t* base, uint32_t sp, Args... args) {
  const uint64_t r1 = ctx.r1.u64;
  const uint64_t values[] = {uint64_t(args)...};
  PPCRegister* const regs[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7};
  for (size_t i = 0; i < sizeof...(Args); ++i) regs[i]->u64 = values[i];
  ctx.r1.u64 = sp;
  Fn(ctx, base);
  ctx.r1.u64 = r1;
  return ctx.r3.u64;
}

struct ScanArgs {
  uint32_t job, index, first, entity, fallback, masks, extra;
};

uint64_t ScanDispatch(PPCContext& ctx, uint8_t* base, uint64_t r3, const ScanArgs& a) {
  const uint64_t r1_entry = ctx.r1.u64;
  const uint32_t sp0 = ctx.r1.u32, sp = sp0 - 368;
  ScanPut32(base, sp, sp0);
  ScanPut32(base, sp0 + 84, a.extra);
  if (!Load32(base, a.entity)) return r3;
  const uint32_t low = Load32(base, sp + 92) & 0xFFu;
  uint32_t r20 = Load32(base, sp + 88) & 0xFF000000u;
  const uint32_t job_flags = Load32(base, a.job + 1408);
  ScanPut32(base, sp + 92, low);
  ScanPut32(base, sp + 88, r20);
  ScanPut32(base, sp + 80, a.first + (a.index << 2));
  r3 = job_flags & 1;
  if (r3) ScanPut32(base, sp + 92, low | 0x40000u);
  const uint8x16_t v1 = vld1q_u8(ctx.v1.u8);
  const uint32x4_t keep = vreinterpretq_u32_u8(vextq_u8(vrev64q_u8(v1), vrev64q_u8(v1), 8));
  const uint32_t bits = kScanBitTable + ((a.index << 4) & 0x1F0u);
  const uint32_t group = uint32_t(int32_t(a.index) >> 5) << 4;
  bool listed = false, shared = false;
  for (uint32_t k = 0; k < Load32(base, a.job + 100); ++k) {
    const uint32_t extra = Load32(base, sp0 + 84);
    const uint32_t mask = Load32(base, a.masks + 4 * k);
    const uint32_t phase = Load32(base, a.job + 4 + 4 * k);
    const uint32x4_t hits = ScanHits(base, bits, (mask ? mask : a.fallback) + group);
    vst1q_u32(reinterpret_cast<uint32_t*>(Host(base, (mask ? sp + 128 : sp + 144) & ~15u)), hits);
    if (ScanAllSet(hits, keep)) continue;
    const uint32_t flags = Load32(base, phase + 268);
    uint32_t result = 1;
    bool culled = false;
    uint32_t reloaded = 0;
    if (flags & 4) {
      culled = ScanAllSet(ScanHits(base, bits, group + extra), keep);
      if (!culled) {
        r3 = CallGuest<sub_835882D8>(ctx, base, sp, a.job, phase, a.entity);
        culled = (r3 & 0xFF) != 0;
      }
      if (!culled) {
        const uint32_t now = Load32(base, a.job + 1408);
        if ((now & 1) ? (flags >> 13) & 1 : (flags >> 12) & 1) {
          r3 = CallGuest<sub_835884C0>(ctx, base, sp, a.job, phase, a.entity);
          culled = (r3 & 0xFF) != 0;
        }
      }
      if (!culled) {
        reloaded = Load32(base, phase + 268);
        if ((reloaded & 0x4000) && (Load16(base, a.entity + 46) & 1))
          culled = ScanTooFar(ctx, base, phase, a.entity, sp + 96);
      }
    } else {
      r3 = CallGuest<sub_835882D8>(ctx, base, sp, a.job, phase, a.entity);
      culled = (r3 & 0xFF) != 0;
      if (!culled) {
        if (flags & 0x20000) {
          r3 = CallGuest<sub_83593FC8>(ctx, base, sp, a.job, phase, a.entity, sp + 88);
          r20 = Load32(base, sp + 88);
        } else if (flags & 0x40000) {
          r3 = CallGuest<sub_83588B58>(ctx, base, sp, a.job, phase, a.entity, sp + 88);
          r20 = Load32(base, sp + 88);
        } else if (flags & 0x80000) {
          r3 = CallGuest<sub_83588A40>(ctx, base, sp, a.job, phase, a.entity, 3);
        } else {
          r3 = CallGuest<sub_83588880>(ctx, base, sp, a.job, phase, a.entity);
        }
        culled = (r3 & 0xFF) != 0;
      }
      if (!culled) {
        const uint8_t lod = Host(base, phase + 344)[0];
        const bool skip = lod != 255 && (Load16(base, a.entity + 10) & 0xF000u) == 0xB000u && (lod & 0x80);
        if (!skip) {
          const uint32_t now = Load32(base, a.job + 1408), again = Load32(base, phase + 268);
          if ((now & 1) ? (again >> 13) & 1 : (again >> 12) & 1) {
            r3 = CallGuest<sub_835884C0>(ctx, base, sp, a.job, phase, a.entity);
            culled = (r3 & 0xFF) != 0;
          }
        }
      }
      if (!culled) {
        reloaded = Load32(base, phase + 268);
        if ((reloaded & 0x4000) && (Load16(base, a.entity + 46) & 1))
          culled = ScanTooFar(ctx, base, phase, a.entity, sp + 112);
      }
    }
    if (culled) continue;
    if ((Load32(base, kScanGlobalFlags) & 1) && !(Load32(base, a.job + 1408) & 1) && (reloaded & 0x18000)) {
      r3 = CallGuest<sub_83593DE8>(ctx, base, sp, a.job, phase, a.entity);
      if (r3 & 0xFF) result = 3;
    }
    if (!(result & 2)) {
      const uint32_t bit = Load32(base, phase + 256), phase_flags = Load32(base, phase + 268);
      r20 = ((ScanShl(1, bit) | r20) & 0x00FFFFFFu) | (r20 & 0xFF000000u);
      ScanPut32(base, sp + 88, r20);
      if (!(phase_flags & 0x01000000u)) listed = true;
    }
    if (Load32(base, phase + 268) & 0x00800000u) shared = true;
  }
  ctx.r1.u64 = r1_entry;
  if (!listed && !shared) return r3;
  uint32_t word = Load32(base, sp + 92);
  if (shared) word |= 0x80000u;
  if (!listed) word |= 0x100000u;
  if ((ScanShl(1, Load32(base, Load32(base, a.job + 160) + 256)) & r20 & 0x00FFFFFFu) &&
      (Load32(base, a.job + 1408) & 2))
    word |= 0x200000u;
  const uint32_t owner = Load32(base, a.job);
  const uint32_t h = Load16(base, a.entity + 10);
  r3 = h >> 10;
  word |= ((h >> 3) & 1) << 22 | ((h >> 1) & 1) << 23 | (r3 & 1) << 24;
  if (!(Load32(base, owner + 9712) & r20 & 0x00FFFFFFu) &&
      !(ScanShl(1, (h >> 4) & 7) & Load32(base, owner + 9708)))
    return r3;
  const uint32_t h2 = Load16(base, a.entity + 10);
  const uint32_t slot = (h >> 4) & 7;
  ctx.fpscr.disableFlushMode();
  float f0 = ScanFloat(base, kPackConstA);
  const float f10 = ScanFloat(base, Load32(base, a.job + 124) + (Load32(base, sp + 80) << 2));
  r3 = (Load32(base, owner + ((((h2 >> 4) & 7) + 2419) << 2)) & 7) << 5 | ((h2 >> 11) & 0x1E) | (word & 0xFFFFFF01u);
  ScanPut32(base, sp + 92, uint32_t(r3));
  uint32_t near = 0;
  if ((h2 & 0x70) == 0x50) {
    const int64_t count = int32_t(Load16(base, a.entity + 8));
    Store64At(base, sp + 80, uint64_t(count));
    near = !(double(float(double(count))) > double(f0));
  }
  const int64_t count = int32_t(Load16(base, a.entity + 8));
  Store64At(base, sp + 80, uint64_t(count));
  const float f9a = ScanFloat(base, owner + ((slot + 2404) << 2));
  float f13 = ScanFloat(base, kPackConstB);
  const float f11a = float(double(count));
  const float f12a = f9a * f11a;
  if (near) f0 = f13;
  f0 = f12a + f0;
  if (!near) f13 = ScanFloat(base, owner + ((slot + 2412) << 2));
  const float f9 = f0 - f13;
  const uint32_t at = Load32(base, a.job + 136), records = Load32(base, a.job + 128);
  ScanPut32Card(base, a.job + 136, at + 1);
  const uint32_t record = (at << 4) + records;
  const float f12 = ScanFloat(base, kScanKeyScale), f11 = ScanFloat(base, kScanKeyBias);
  const float f8 = f10 - f9;
  const float f7 = double(f8) >= 0.0 ? f10 : f9;
  const uint32_t id = Load32(base, a.entity);
  ScanPut32Card(base, record + 4, std::bit_cast<uint32_t>(f10));
  ScanPut32Card(base, record, id);
  const float f6 = f7 - f0;
  const float f5 = double(f6) >= 0.0 ? f0 : f7;
  const float f4 = f0 - f5;
  const float f3 = f4 / f13;
  const float f2 = fmaf(f3, f12, f11);
  const double d2 = double(f2);
  const int64_t f1 = std::isnan(d2)               ? int64_t(0x8000000000000000ULL)
                     : d2 > double(LLONG_MAX) ? LLONG_MAX
                                                : simde_mm_cvttsd_si64(simde_mm_load_sd(&d2));
  Store64At(base, sp + 80, uint64_t(f1));
  r20 = (Load32(base, sp + 84) & 0xFFu) << 24 | (r20 & 0x00FFFFFFu);
  ScanPut32(base, sp + 88, r20);
  r3 = Load64At(base, sp + 88);
  Store64At(base, record + 8, r3);
  MarkCards(base, record + 8, 8);
  ctx.f1.s64 = f1;
  if (Load32(base, a.job + 136) < 32) return r3;
  ctx.r6.u64 = uint64_t(at) + 1;
  ctx.f2.f64 = d2;
  ctx.f3.f64 = double(f3);
  ctx.f4.f64 = double(f4);
  ctx.f5.f64 = double(f5);
  ctx.f6.f64 = double(f6);
  ctx.f7.f64 = double(f7);
  ctx.f8.f64 = double(f8);
  ctx.f9.f64 = double(f9);
  ctx.f10.f64 = double(f10);
  ctx.f11.f64 = double(f11);
  ctx.f12.f64 = double(f12);
  ctx.f13.f64 = double(f13);
  ctx.r1.u32 = sp;
  ctx.r3.u64 = a.job;
  sub_83587E50(ctx, base);
  r3 = ctx.r3.u64;
  ScanPut32Card(base, a.job + 136, 0);
  ctx.r1.u64 = r1_entry;
  return r3;
}

void ScanNative(PPCContext& ctx, uint8_t* base) {
  ctx.r3.u64 = ScanDispatch(ctx, base, ctx.r3.u64,
                            {ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32});
}

void ScanOriginal(PPCContext& ctx, uint8_t* base) { __imp__sub_83594868(ctx, base); }

bool ScanSame(const PPCContext& a, const PPCContext& b) {
  return a.r3.u64 == b.r3.u64 && a.r1.u64 == b.r1.u64 && a.f1.u64 == b.f1.u64;
}

}  // namespace

#endif

REX_HOOK_RAW(sub_83594868) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_dispatch))) [[likely]] {
    if (CheckNow()) [[unlikely]] {
      const uint32_t at = Load32(base, ctx.r3.u32 + 136);
      if (at + 1 < 32) {
        const uint32_t sp0 = ctx.r1.u32;
        Differential(g_dispatch, ctx, base, ScanOriginal,
                     {{sp0 - 368, 4}, {sp0 - 288, 80}, {sp0 + 84, 4}, {ctx.r3.u32 + 136, 4},
                      {Load32(base, ctx.r3.u32 + 128) + (at << 4), 16}},
                     ScanSame, ScanNative);
        return;
      }
    }
    ScanNative(ctx, base);
    return;
  }
#endif
  __imp__sub_83594868(ctx, base);
}

REX_HOOK_RAW(sub_83449860) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_anim_copy)) && AnimCopyRunnable(base, ctx.r3.u32)) {
    if (CheckNow()) [[unlikely]] {
      const uint32_t job = ctx.r3.u32;
      const uint32_t first = Load32(base, job + 12), count = Load32(base, job + 16), out = Load32(base, job),
                     table = Load32(base, job + 4);
      const uint32_t groups = ((Load16(base, table) + 3u) >> 2) + ((Load16(base, table + 2) + 3u) >> 2) +
                              ((Load16(base, table + 4) + 3u) >> 2);
      uint32_t written = Host(base, job + 24)[0] ? 0 : Load32(base, job + 60);
      for (uint32_t i = 0; i < groups * 4; ++i)
        written = std::max(written, ((out + Load16(base, table + 16 + 4 * i)) & ~15u) + 16 - out);
      Differential(g_anim_copy, ctx, base, __imp__sub_83449860, {{first, count * 64}, {out, written}}, SameResult,
                   AnimCopy83449860);
      return;
    }
    AnimCopy83449860(ctx, base);
    return;
  }
#endif
  __imp__sub_83449860(ctx, base);
}


#if defined(__aarch64__)

namespace {

constexpr uint32_t kMixState = 0x83D00000u;
constexpr uint32_t kMixScratch = 0x83D04000u;
constexpr uint32_t kMixRoutes = 0x8398C2C0u;
constexpr uint32_t kMixFilterScale = 0x820AB6B0u;
constexpr uint32_t kMixFilterArg = 0x820AB6C0u;
constexpr uint32_t kMixFadeA = 0x820AB6E0u;
constexpr uint32_t kMixFadeB = 0x820AB6F0u;
constexpr uint32_t kMixFadeStep = 0x820AB700u;
constexpr uint32_t kMixRampScale = 0x820AB740u;
constexpr uint32_t kMixRampLanes = 0x820E6500u;
constexpr uint32_t kMixFilterPerm = 0x8202E090u;

inline void MixPut(uint8_t* base, uint32_t a, simde__m128 v) {
  ScanPutGuestPs(base, a, v);
  MarkCards(base, a & ~15u, 16);
}

inline simde__m128 MixSplat(simde__m128 v, int lane) {
  const simde__m128i i = simde_mm_castps_si128(v);
  switch (lane) {
    case 0: return simde_mm_castsi128_ps(simde_mm_shuffle_epi32(i, 0xFF));
    case 1: return simde_mm_castsi128_ps(simde_mm_shuffle_epi32(i, 0xAA));
    case 2: return simde_mm_castsi128_ps(simde_mm_shuffle_epi32(i, 0x55));
    default: return simde_mm_castsi128_ps(simde_mm_shuffle_epi32(i, 0x00));
  }
}

inline simde__m128 MixPerm(simde__m128 a, simde__m128 b, simde__m128i c) {
  return simde_mm_castsi128_ps(rex::ppc::simde_mm_perm_epi8_(simde_mm_castps_si128(a), simde_mm_castps_si128(b), c));
}

inline simde__m128 MixMerge(simde__m128 a, simde__m128 b) {
  return simde_mm_blend_ps(a, simde_mm_permute_ps(b, 78), 3);
}

inline simde__m128 MixAdd(simde__m128 a, simde__m128 b, simde__m128 c) {
  return NrFmaS(a, b, c);
}

inline simde__m128 MixGains(simde__m128i halves, bool high) {
  const simde__m128i words = simde_mm_cvtepi16_epi32(high ? simde_mm_unpackhi_epi64(halves, halves) : halves);
  return simde_mm_mul_ps(simde_mm_cvtepi32_ps(words), simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x38000000))));
}

void MixChannel(uint8_t* base, const float32x4_t* src_le, uint32_t dst, float start, float end) {
  uint8_t* out = Host(base, dst);
  if (start == end) {
    const float32x4_t g = vdupq_n_f32(start + 0.0f);
    for (int i = 0; i < 64; i += 2) {
      const int off = i * 16;
      const float32x4_t y0 = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(out + off)));
      const float32x4_t y1 = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(out + off + 16)));
      vst1q_u8(out + off, vrev32q_u8(vreinterpretq_u8_f32(NrFma(src_le[i], g, y0))));
      vst1q_u8(out + off + 16, vrev32q_u8(vreinterpretq_u8_f32(NrFma(src_le[i + 1], g, y1))));
    }
    MarkCards(base, dst, 1024);
    return;
  }
  const float32x4_t s = vdupq_n_f32(start);
  const float32x4_t d = vmulq_f32(vsubq_f32(vdupq_n_f32(end), s), LoadV(base, kMixRampScale));
  const float32x4_t off_v = vmulq_f32(d, LoadV(base, kMixRampLanes));
  const float32x4_t step = vmulq_f32(d, vdupq_n_f32(8.0f));
  float32x4_t g0 = vaddq_f32(s, off_v);
  float32x4_t g1 = NrFma(vdupq_n_f32(2.0f), off_v, s);
  for (int i = 0; i < 64; i += 2) {
    const int off = i * 16;
    const float32x4_t y0 = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(out + off)));
    const float32x4_t y1 = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(out + off + 16)));
    vst1q_u8(out + off, vrev32q_u8(vreinterpretq_u8_f32(NrFma(src_le[i], g0, y0))));
    vst1q_u8(out + off + 16, vrev32q_u8(vreinterpretq_u8_f32(NrFma(src_le[i + 1], g1, y1))));
    g0 = vaddq_f32(g0, step);
    g1 = vaddq_f32(g1, step);
  }
  MarkCards(base, dst, 1024);
}

inline float32x4_t RampLanes(float32x4_t v) {
  const float32x4_t pairs = vrev64q_f32(v);
  return vextq_f32(pairs, pairs, 2);
}

template <int kLane>
inline float32x4_t RampSample(uint8_t* base, uint32_t at, float32x4_t x, float32x4_t& gain, float32x4_t step) {
  const float32x4_t d = NrFma(vdupq_laneq_f32(x, kLane), gain, LoadV(base, at));
  StoreV(base, at, d);
  gain = vaddq_f32(gain, step);
  return d;
}

void Ramp831B5F98(PPCContext& ctx, uint8_t* base) {
  const uint32_t src = ctx.r3.u32, dst = ctx.r4.u32;
  ctx.fpscr.enableFlushMode();
  float32x4_t gain = RampLanes(vld1q_f32(ctx.v1.f32)), step = RampLanes(vld1q_f32(ctx.v2.f32));
  __asm__ volatile("" : "+w"(gain), "+w"(step));
  float32x4_t x = gain, d = gain;
  for (uint32_t j = 0; j < 16; ++j) {
    x = LoadV(base, src + 16 * j);
    const uint32_t out = dst + 64 * j;
    RampSample<0>(base, out, x, gain, step);
    RampSample<1>(base, out + 16, x, gain, step);
    RampSample<2>(base, out + 32, x, gain, step);
    d = RampSample<3>(base, out + 48, x, gain, step);
  }
  vst1q_f32(ctx.v0.f32, RampLanes(gain));
  vst1q_f32(ctx.v9.f32, vdupq_laneq_f32(x, 0));
  vst1q_f32(ctx.v10.f32, vdupq_laneq_f32(x, 1));
  vst1q_f32(ctx.v11.f32, vdupq_laneq_f32(x, 2));
  vst1q_f32(ctx.v12.f32, vdupq_laneq_f32(x, 3));
  vst1q_f32(ctx.v13.f32, RampLanes(d));
  ctx.r9.u64 = 16;
  ctx.r10.u64 = ctx.r3.u64 + 256;
  MarkCards(base, dst & ~15u, 1024);
}

bool RampSame(const PPCContext& a, const PPCContext& b) {
  return std::memcmp(a.v0.u8, b.v0.u8, 16) == 0 && std::memcmp(a.v9.u8, b.v9.u8, 16) == 0 &&
         std::memcmp(a.v10.u8, b.v10.u8, 16) == 0 && std::memcmp(a.v11.u8, b.v11.u8, 16) == 0 &&
         std::memcmp(a.v12.u8, b.v12.u8, 16) == 0 && std::memcmp(a.v13.u8, b.v13.u8, 16) == 0 &&
         a.r9.u64 == b.r9.u64 && a.r10.u64 == b.r10.u64;
}

uint32_t MixTarget(uint8_t* base, uint32_t voice, uint32_t route, uint32_t& entry) {
  const uint32_t h = Load16(base, voice + 308 + 2 * route);
  if (h == 0xFFFF) return 0;
  entry = h >= 512 ? 0u : ((h + 388) << 3) + Load32(base, kMixRoutes);
  const uint32_t obj = ((Load32(base, entry + 4) >> 6) & 0x3FF) * 208 + Load32(base, kMixState + 17424);
  return int32_t(Load32(base, obj + 200)) < 0 ? 0 : obj + 16;
}

struct MixPlan {
  bool runnable = true, checkable = true;
  std::vector<Region> regions;
};

bool MixRunnable(uint8_t* base, uint32_t voice) {
  const uint32_t buffers = Load32(base, Load32(base, kMixState + 17488) + 1040);
  const uint32_t src = (Load32(base, voice + 304) << 10) + buffers;
  if ((src & 15) || (buffers & 15) || !Flat(src, 1024)) return false;
  for (uint32_t r = 0; r < 8; ++r) {
    uint32_t entry = 0;
    const uint32_t target = MixTarget(base, voice, r, entry);
    if (!target) continue;
    const uint32_t channels = ((Load32(base, entry + 4) >> 3) & 7) + 1;
    const uint32_t n = Load32(base, target + 192) != 1 ? 4 : channels == 1 ? 1 : channels == 2 ? 2 : channels < 6 ? 4 : 6;
    for (uint32_t c = 0; c < n; ++c) {
      const uint32_t dst = (uint32_t(Load16(base, target + 148 + 2 * c)) << 10) + buffers;
      if (!Flat(dst, 1024) || (uint64_t(dst) < uint64_t(src) + 1024 && uint64_t(src) < uint64_t(dst) + 1024) ||
          (uint64_t(dst) < uint64_t(kMixScratch) + 1024 && uint64_t(kMixScratch) < uint64_t(dst) + 1024))
        return false;
    }
  }
  return true;
}

MixPlan PlanMix(uint8_t* base, uint32_t voice) {
  MixPlan p;
  const uint32_t src = (Load32(base, voice + 304) << 10) + Load32(base, Load32(base, kMixState + 17488) + 1040);
  const uint32_t buffers = Load32(base, Load32(base, kMixState + 17488) + 1040);
  if ((src & 15) || (buffers & 15) || !Flat(src, 1024)) p.runnable = false;
  p.regions = {{kMixScratch, 1024}, {voice + 16, 32}, {voice + 64, 256}};
  for (uint32_t r = 0; r < 8; ++r) {
    uint32_t entry = 0;
    const uint32_t target = MixTarget(base, voice, r, entry);
    if (!target) continue;
    p.regions.push_back({target + 180, 4});
    if (!Host(base, target + 200)[0]) p.checkable = false;
    const uint32_t channels = ((Load32(base, entry + 4) >> 3) & 7) + 1;
    const uint32_t n = Load32(base, target + 192) != 1 ? 4 : channels == 1 ? 1 : channels == 2 ? 2 : channels < 6 ? 4 : 6;
    for (uint32_t c = 0; c < n; ++c) {
      const uint32_t dst = (uint32_t(Load16(base, target + 148 + 2 * c)) << 10) + buffers;
      if (!Flat(dst, 1024) || (uint64_t(dst) < uint64_t(src) + 1024 && uint64_t(src) < uint64_t(dst) + 1024) ||
          (uint64_t(dst) < uint64_t(kMixScratch) + 1024 && uint64_t(kMixScratch) < uint64_t(dst) + 1024))
        p.runnable = false;
      p.regions.push_back({dst, 1024});
    }
  }
  return p;
}

constexpr uint32_t kFilterBuffers = 4096;
constexpr uint32_t kFilterVoices = 32;
constexpr uint32_t kFilterParams = 48;

struct FilteredVoice {
  uint32_t voice, source;
  uint8_t flags;
  std::array<uint8_t, kFilterParams> params;
  std::array<uint8_t, 16> low, high;
  alignas(16) std::array<uint8_t, 1024> samples;
};

struct FilterCoefs {
  std::array<uint8_t, 16> cutoffs;
  float low, high, low_in, high_in;
  bool known;
};

struct FilterLanes {
  alignas(16) float low_decay[4], low_in[4], high_decay[4], high_in[4], low[4], high[4];
  alignas(16) uint32_t single[4];
  const uint8_t* in[4];
  uint8_t* out[4];
};

std::array<FilteredVoice, kFilterVoices> g_filtered;
uint32_t g_filtered_count = 0;
std::array<bool, kFilterBuffers> g_filtered_source{};
std::array<FilterCoefs, 128> g_filter_coefs{};

void DropFiltered() {
  for (uint32_t i = 0; i < g_filtered_count; ++i) g_filtered_source[g_filtered[i].source] = false;
  g_filtered_count = 0;
}

void MixBufferWritten(uint32_t buffer) {
  if (buffer < kFilterBuffers && g_filtered_source[buffer]) [[unlikely]] DropFiltered();
}

const FilteredVoice* FindFiltered(uint8_t* base, uint32_t voice, uint32_t source) {
  for (uint32_t i = 0; i < g_filtered_count; ++i) {
    const FilteredVoice& f = g_filtered[i];
    if (f.voice != voice) continue;
    const bool same = f.source == source && f.flags == Host(base, voice + 332)[0] &&
                      std::memcmp(f.params.data(), Host(base, voice), kFilterParams) == 0;
    return same ? &f : nullptr;
  }
  return nullptr;
}

const FilterCoefs& CoefsOf(PPCContext& ctx, uint8_t* base, uint32_t voice, uint32_t slot) {
  FilterCoefs& c = g_filter_coefs[slot];
  if (c.known && std::memcmp(c.cutoffs.data(), Host(base, voice), 16) == 0) return c;
  std::memcpy(c.cutoffs.data(), Host(base, voice), 16);
  ctx.fpscr.enableFlushMode();
  simde_mm_store_ps(ctx.v1.f32, ScanGuestPs(base, kMixFilterArg));
  simde_mm_store_ps(ctx.v2.f32, simde_mm_mul_ps(ScanGuestPs(base, voice), ScanGuestPs(base, kMixFilterScale)));
  sub_82210100(ctx, base);
  ctx.fpscr.enableFlushMode();
  const simde__m128 decay = simde_mm_load_ps(ctx.v1.f32);
  const simde__m128 in = simde_mm_sub_ps(simde_mm_set1_ps(1.0f), decay);
  c.low = simde_mm_cvtss_f32(MixSplat(decay, 0));
  c.high = simde_mm_cvtss_f32(MixSplat(decay, 1));
  c.low_in = simde_mm_cvtss_f32(MixSplat(in, 0));
  c.high_in = simde_mm_cvtss_f32(MixSplat(in, 1));
  c.known = true;
  return c;
}

void Transpose(float32x4_t (&v)[4]) {
  const float32x4x2_t a = vtrnq_f32(v[0], v[1]), b = vtrnq_f32(v[2], v[3]);
  v[0] = vcombine_f32(vget_low_f32(a.val[0]), vget_low_f32(b.val[0]));
  v[1] = vcombine_f32(vget_low_f32(a.val[1]), vget_low_f32(b.val[1]));
  v[2] = vcombine_f32(vget_high_f32(a.val[0]), vget_high_f32(b.val[0]));
  v[3] = vcombine_f32(vget_high_f32(a.val[1]), vget_high_f32(b.val[1]));
}

template <uint32_t kGroups>
void RunFilters(FilterLanes* lanes) {
  float32x4_t low_decay[kGroups], low_in[kGroups], high_decay[kGroups], high_in[kGroups], low[kGroups], high[kGroups];
  uint32x4_t single[kGroups];
  for (uint32_t g = 0; g < kGroups; ++g) {
    low_decay[g] = vld1q_f32(lanes[g].low_decay);
    low_in[g] = vld1q_f32(lanes[g].low_in);
    high_decay[g] = vld1q_f32(lanes[g].high_decay);
    high_in[g] = vld1q_f32(lanes[g].high_in);
    low[g] = vld1q_f32(lanes[g].low);
    high[g] = vld1q_f32(lanes[g].high);
    single[g] = vld1q_u32(lanes[g].single);
  }
  for (uint32_t at = 0; at < 1024; at += 16) {
    float32x4_t x[kGroups][4];
    for (uint32_t g = 0; g < kGroups; ++g) {
      for (uint32_t k = 0; k < 4; ++k) x[g][k] = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(lanes[g].in[k] + at)));
      Transpose(x[g]);
    }
    for (uint32_t s = 0; s < 4; ++s) {
      for (uint32_t g = 0; g < kGroups; ++g) {
        low[g] = NrFma(low_decay[g], low[g], vmulq_f32(low_in[g], x[g][s]));
        high[g] = NrFma(high_decay[g], high[g], vmulq_f32(high_in[g], low[g]));
        x[g][s] = vbslq_f32(single[g], low[g], vsubq_f32(low[g], high[g]));
      }
    }
    for (uint32_t g = 0; g < kGroups; ++g) {
      Transpose(x[g]);
      for (uint32_t k = 0; k < 4; ++k) vst1q_u8(lanes[g].out[k] + at, vrev32q_u8(vreinterpretq_u8_f32(x[g][k])));
    }
  }
  for (uint32_t g = 0; g < kGroups; ++g) {
    vst1q_f32(lanes[g].low, low[g]);
    vst1q_f32(lanes[g].high, high[g]);
  }
}

bool SameLanes(const uint8_t* p) { return std::memcmp(p, p + 4, 12) == 0; }

float BigFloat(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return std::bit_cast<float>(__builtin_bswap32(v));
}

void PutLanes(std::array<uint8_t, 16>& to, float v) {
  vst1q_u8(to.data(), vrev32q_u8(vreinterpretq_u8_f32(vdupq_n_f32(v))));
}

void FilterGroup(PPCContext& ctx, uint8_t* base, uint32_t mixer, uint32_t first, uint32_t count) {
  FilterLanes lanes[2];
  const uint32_t groups = count > 4 ? 2 : 1;
  for (uint32_t i = 0; i < groups * 4; ++i) {
    FilteredVoice& f = g_filtered[first + std::min(i, count - 1)];
    FilterLanes& l = lanes[i / 4];
    const uint32_t k = i % 4;
    const FilterCoefs& c = CoefsOf(ctx, base, f.voice, (f.voice - mixer - 6688) / 336);
    const bool twin = f.flags & 0x10;
    l.low_decay[k] = c.low;
    l.low_in[k] = c.low_in;
    l.high_decay[k] = twin ? c.high : 0.0f;
    l.high_in[k] = twin ? c.high_in : 0.0f;
    l.low[k] = BigFloat(f.low.data());
    l.high[k] = twin ? BigFloat(f.high.data()) : 0.0f;
    l.single[k] = twin ? 0u : ~0u;
    l.in[k] = Host(base, (f.source << 10) + Load32(base, Load32(base, kMixState + 17488) + 1040));
    l.out[k] = f.samples.data();
  }
  ctx.fpscr.enableFlushMode();
  groups == 2 ? RunFilters<2>(lanes) : RunFilters<1>(lanes);
  for (uint32_t i = 0; i < count; ++i) {
    FilteredVoice& f = g_filtered[first + i];
    PutLanes(f.low, lanes[i / 4].low[i % 4]);
    if (f.flags & 0x10) PutLanes(f.high, lanes[i / 4].high[i % 4]);
  }
}

uint64_t Mix831CAF88(PPCContext& ctx, uint8_t* base) {
  const uint32_t voice = ctx.r3.u32;
  uint64_t r3 = ctx.r3.u64;
  const uint32_t index = Load32(base, voice + 304);
  if (index >= 0xFFFF) return r3;
  const uint32_t sp0 = ctx.r1.u32, sp = sp0 - 320;
  uint32_t src = (index << 10) + Load32(base, Load32(base, kMixState + 17488) + 1040);
  const uint8_t flags = Host(base, voice + 332)[0];
  ctx.fpscr.enableFlushMode();
  if (const FilteredVoice* done = flags & 0x30 ? FindFiltered(base, voice, index) : nullptr) {
    std::memcpy(Host(base, kMixScratch), done->samples.data(), 1024);
    MarkCards(base, kMixScratch, 1024);
    std::memcpy(Host(base, (voice + 16) & ~15u), done->high.data(), 16);
    std::memcpy(Host(base, (voice + 32) & ~15u), done->low.data(), 16);
    MarkCards(base, (voice + 16) & ~15u, 32);
    src = kMixScratch;
  } else if (flags & 0x30) {
    const simde__m128 a = ScanGuestPs(base, kMixFilterArg);
    const simde__m128 b = simde_mm_mul_ps(ScanGuestPs(base, voice), ScanGuestPs(base, kMixFilterScale));
    simde_mm_store_ps(ctx.v1.f32, a);
    simde_mm_store_ps(ctx.v2.f32, b);
    sub_82210100(ctx, base);
    ctx.fpscr.enableFlushMode();
    const simde__m128 v1 = simde_mm_load_ps(ctx.v1.f32);
    const simde__m128 v0 = MixSplat(v1, 0), v13 = MixSplat(v1, 1);
    simde__m128 v12 = ScanGuestPs(base, voice + 32), v10 = ScanGuestPs(base, voice + 16);
    const simde__m128 v59 = simde_mm_sub_ps(simde_mm_set1_ps(1.0f), v1);
    const simde__m128 v63 = MixSplat(v59, 0), v62 = MixSplat(v59, 1);
    const simde__m128i perm = simde_mm_castps_si128(ScanGuestPs(base, kMixFilterPerm));
    const bool twin = Host(base, voice + 332)[0] & 0x10;
    uint32_t in = src, out = kMixScratch;
    for (int i = 0; i < 64; ++i, in += 16, out += 16) {
      const simde__m128 x = ScanGuestPs(base, in);
      const simde__m128 x0 = MixSplat(x, 0), x1 = MixSplat(x, 1), x2 = MixSplat(x, 2), x3 = MixSplat(x, 3);
      if (!twin) {
        simde__m128 a13 = simde_mm_mul_ps(v63, x0), a11 = simde_mm_mul_ps(v63, x1), a9 = simde_mm_mul_ps(v63, x2),
                    a8 = simde_mm_mul_ps(v63, x3);
        a13 = MixAdd(v0, v12, a13);
        v12 = MixAdd(v0, a13, a11);
        a11 = MixAdd(v0, v12, a9);
        const simde__m128 lo = MixPerm(a13, v12, perm);
        v12 = MixAdd(v0, a11, a8);
        ScanPutGuestPs(base, out, MixMerge(lo, MixPerm(a11, v12, perm)));
      } else {
        simde__m128 a11 = simde_mm_mul_ps(v63, x0), a9 = simde_mm_mul_ps(v63, x1), a8 = simde_mm_mul_ps(v63, x2),
                    a6 = simde_mm_mul_ps(v63, x3);
        v12 = MixAdd(v0, v12, a11);
        a11 = MixAdd(v0, v12, a9);
        a9 = simde_mm_mul_ps(v62, v12);
        a9 = MixAdd(v13, v10, a9);
        v10 = MixAdd(v0, a11, a8);
        a8 = simde_mm_mul_ps(v62, a11);
        simde__m128 d61 = simde_mm_sub_ps(v12, a9);
        v12 = MixAdd(v0, v10, a6);
        a8 = MixAdd(v13, a9, a8);
        a9 = simde_mm_mul_ps(v62, v10);
        simde__m128 d60 = simde_mm_sub_ps(a11, a8);
        a9 = MixAdd(v13, a8, a9);
        a11 = simde_mm_mul_ps(v62, v12);
        const simde__m128 lo = MixPerm(d61, d60, perm);
        d61 = simde_mm_sub_ps(v10, a9);
        a11 = MixAdd(v13, a9, a11);
        v10 = a11;
        d60 = simde_mm_sub_ps(v12, v10);
        ScanPutGuestPs(base, out, MixMerge(lo, MixPerm(d61, d60, perm)));
      }
    }
    MarkCards(base, kMixScratch, 1024);
    MixPut(base, voice + 16, v10);
    MixPut(base, voice + 32, v12);
    src = kMixScratch;
  } else {
    MixPut(base, voice + 16, simde_mm_setzero_ps());
    MixPut(base, voice + 32, simde_mm_setzero_ps());
  }
  if (Host(base, voice + 332)[0] & 0x80) {
    simde__m128 a = ScanGuestPs(base, kMixFadeA), b = ScanGuestPs(base, kMixFadeB);
    const simde__m128 step = ScanGuestPs(base, kMixFadeStep);
    uint32_t in = src, out = kMixScratch;
    for (int i = 0; i < 32; ++i, in += 32, out += 32) {
      const simde__m128 y0 = simde_mm_mul_ps(ScanGuestPs(base, in), a);
      a = simde_mm_add_ps(a, step);
      const simde__m128 y1 = simde_mm_mul_ps(ScanGuestPs(base, in + 16), b);
      b = simde_mm_add_ps(b, step);
      ScanPutGuestPs(base, out, y0);
      ScanPutGuestPs(base, out + 16, y1);
    }
    MarkCards(base, kMixScratch, 1024);
    src = kMixScratch;
  }
  alignas(16) float32x4_t src_le[64];
  bool src_le_ready = false;
  for (uint32_t r = 0; r < 8; ++r) {
    const uint32_t gains = voice + 64 + 32 * r;
    uint32_t entry = 0;
    const uint32_t target = MixTarget(base, voice, r, entry);
    if (!target) continue;
    const bool invert = (Load32(base, entry + 4) >> 2) & 1;
    const simde__m128i now = simde_mm_castps_si128(ScanGuestPs(base, gains));
    const simde__m128i next = simde_mm_castps_si128(ScanGuestPs(base, gains - 16));
    simde__m128 v124 = MixGains(now, false), v126 = MixGains(now, true), v125 = MixGains(next, false),
                v127 = MixGains(next, true);
    if (invert) {
      const simde__m128 minus = simde_mm_set1_ps(-1.0f);
      v127 = simde_mm_mul_ps(v127, minus);
      v125 = simde_mm_mul_ps(v125, minus);
      v126 = simde_mm_mul_ps(v126, minus);
      v124 = simde_mm_mul_ps(v124, minus);
    }
    r3 = CallGuest<sub_831C86F8>(ctx, base, sp, target);
    ctx.fpscr.enableFlushMode();
    ScanPut32Card(base, target + 180, Load32(base, target + 180) + 1);
    if (Host(base, target + 200)[0]) {
      const uint32_t channels = ((Load32(base, entry + 4) >> 3) & 7) + 1;
      const uint32_t buffers = Load32(base, Load32(base, kMixState + 17488) + 1040);
      if (int32_t(Load32(base, target + 192)) != 1) {
        const uint32_t h0 = uint32_t(Load16(base, target + 148)) << 10, h1 = uint32_t(Load16(base, target + 150)) << 10,
                       h2 = uint32_t(Load16(base, target + 152)) << 10, h3 = uint32_t(Load16(base, target + 154)) << 10;
        for (const uint32_t h : {h0, h1, h2, h3}) MixBufferWritten(h >> 10);
        ctx.r3.u64 = src == kMixScratch ? uint64_t(int64_t(int32_t(src))) : uint64_t(src);
        ctx.r4.u64 = uint64_t(h0) + buffers;
        ctx.r5.u64 = uint64_t(h1) + buffers;
        ctx.r6.u64 = uint64_t(h2) + buffers;
        ctx.r7.u64 = uint64_t(h3) + buffers;
        ctx.r8.u64 = h1;
        ctx.r9.u64 = h2;
        ctx.r10.u64 = h3;
        simde_mm_store_ps(ctx.v1.f32, v126);
        simde_mm_store_ps(ctx.v2.f32, v127);
        ctx.r1.u32 = sp;
        sub_831BC8B0(ctx, base);
        ctx.r1.u32 = sp0;
        r3 = ctx.r3.u64;
      } else {
        const float start[6] = {simde_mm_cvtss_f32(MixSplat(v126, 0)), simde_mm_cvtss_f32(MixSplat(v126, 1)),
                                simde_mm_cvtss_f32(MixSplat(v126, 2)), simde_mm_cvtss_f32(MixSplat(v126, 3)),
                                simde_mm_cvtss_f32(MixSplat(v124, 0)), simde_mm_cvtss_f32(MixSplat(v124, 1))};
        const float end[6] = {simde_mm_cvtss_f32(MixSplat(v127, 0)), simde_mm_cvtss_f32(MixSplat(v127, 1)),
                              simde_mm_cvtss_f32(MixSplat(v127, 2)), simde_mm_cvtss_f32(MixSplat(v127, 3)),
                              simde_mm_cvtss_f32(MixSplat(v125, 0)), simde_mm_cvtss_f32(MixSplat(v125, 1))};
        const uint32_t n = channels == 1 ? 1 : channels == 2 ? 2 : channels < 6 ? 4 : 6;
        for (uint32_t c = 0; c < n; ++c) {
          MixBufferWritten(Load16(base, target + 148 + 2 * c));
          if (!src_le_ready) {
            const uint8_t* in = Host(base, src);
            for (int i = 0; i < 64; ++i)
              src_le[i] = vreinterpretq_f32_u8(vrev32q_u8(vld1q_u8(in + i * 16)));
            src_le_ready = true;
          }
          MixChannel(base, src_le, (uint32_t(Load16(base, target + 148 + 2 * c)) << 10) + buffers, start[c], end[c]);
        }
      }
    }
    std::memcpy(Host(base, gains & ~15u), Host(base, (gains - 16) & ~15u), 16);
    MarkCards(base, gains & ~15u, 16);
  }
  ctx.r1.u32 = sp0;
  return r3;
}

void MixNative(PPCContext& ctx, uint8_t* base) { ctx.r3.u64 = Mix831CAF88(ctx, base); }

void CountFilteredMix(uint8_t* base, uint32_t voice) {
  static std::atomic<uint64_t> filtered{0};
  if (!(Host(base, voice + 332)[0] & 0x30) || !FindFiltered(base, voice, Load32(base, voice + 304))) return;
  const uint64_t n = filtered.fetch_add(1, std::memory_order_relaxed) + 1;
  if ((n & (n - 1)) == 0) REXLOG_INFO("[native-rewrites] voice mix: {} checks used a voice filtered in a group", n);
}

}  // namespace

#endif

namespace gtav {

void FilterVoices([[maybe_unused]] PPCContext& ctx, [[maybe_unused]] uint8_t* base, [[maybe_unused]] uint32_t mixer,
                  [[maybe_unused]] const uint32_t* voices, [[maybe_unused]] uint32_t count) {
#if defined(__aarch64__)
  DropFiltered();
  if (!Enabled(REXCVAR_GET(gtav_nr_mix))) return;
  for (uint32_t i = 0; i < count && g_filtered_count < kFilterVoices; ++i) {
    const uint32_t voice = voices[i], source = Load32(base, voice + 304);
    const uint8_t flags = Host(base, voice + 332)[0];
    if (!(flags & 0x30) || source >= kFilterBuffers || (voice & 15) || !SameLanes(Host(base, voice + 32)) ||
        ((flags & 0x10) && !SameLanes(Host(base, voice + 16))))
      continue;
    FilteredVoice& f = g_filtered[g_filtered_count++];
    f.voice = voice;
    f.source = source;
    f.flags = flags;
    std::memcpy(f.params.data(), Host(base, voice), kFilterParams);
    std::memcpy(f.high.data(), Host(base, voice + 16), 16);
    std::memcpy(f.low.data(), Host(base, voice + 32), 16);
    g_filtered_source[source] = true;
  }
  for (uint32_t first = 0; first < g_filtered_count; first += 8)
    FilterGroup(ctx, base, mixer, first, std::min(g_filtered_count - first, 8u));
#endif
}

void ForgetFilteredVoices() {
#if defined(__aarch64__)
  DropFiltered();
#endif
}

bool TryNativeMix(PPCContext& ctx, uint8_t* base) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_mix)) && Load32(base, ctx.r3.u32 + 304) < 0xFFFF) {
    if (CheckNow()) [[unlikely]] {
      const MixPlan plan = PlanMix(base, ctx.r3.u32);
      if (plan.runnable) {
        if (plan.checkable) {
          CountFilteredMix(base, ctx.r3.u32);
          Differential(g_mix, ctx, base, __imp__sub_831CAF88, plan.regions, SameResult, MixNative);
          return true;
        }
        ctx.r3.u64 = Mix831CAF88(ctx, base);
        return true;
      }
      return false;
    }
    if (MixRunnable(base, ctx.r3.u32)) {
      ctx.r3.u64 = Mix831CAF88(ctx, base);
      return true;
    }
  }
#endif
  return false;
}

void NativeMix(PPCContext& ctx, uint8_t* base) {
  if (!TryNativeMix(ctx, base)) __imp__sub_831CAF88(ctx, base);
}

void NativeRamp(PPCContext& ctx, uint8_t* base) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_ramp))) {
    if (CheckNow()) [[unlikely]] {
      Differential(g_ramp, ctx, base, __imp__sub_831B5F98, {{ctx.r4.u32 & ~15u, 1024}}, RampSame, Ramp831B5F98);
      return;
    }
    Ramp831B5F98(ctx, base);
    return;
  }
#endif
  __imp__sub_831B5F98(ctx, base);
}

}  // namespace gtav

#if defined(__aarch64__)

namespace {

constexpr uint32_t kHizScaleA = 0x820450A8u;
constexpr uint32_t kHizScaleB = 0x82001A6Cu;
constexpr uint32_t kHizBiasA = 0x820A8EB0u;
constexpr uint32_t kHizBiasB = 0x820A8EC0u;
constexpr uint32_t kHizVisible = 0x82003B40u;
constexpr uint32_t kHizMaxColumns = 64;

inline simde__m128 HizMax(simde__m128 a, simde__m128 b) {
  const simde__m128 n = simde_mm_cmpunord_ps(a, b);
  return simde_mm_or_ps(simde_mm_andnot_ps(n, simde_mm_max_ps(a, b)), simde_mm_and_ps(n, simde_mm_add_ps(a, b)));
}

inline simde__m128 HizMin(simde__m128 a, simde__m128 b) {
  const simde__m128 n = simde_mm_cmpunord_ps(a, b);
  return simde_mm_or_ps(simde_mm_andnot_ps(n, simde_mm_min_ps(a, b)), simde_mm_and_ps(n, simde_mm_add_ps(a, b)));
}

inline simde__m128 HizSelect(simde__m128 a, simde__m128 b, simde__m128 mask) {
  return simde_mm_or_ps(simde_mm_andnot_ps(mask, a), simde_mm_and_ps(mask, b));
}

inline simde__m128 HizSplatWord(uint8_t* base, uint32_t a) { return simde_mm_set1_ps(ScanFloat(base, a)); }

template <int kImm>
inline simde__m128 HizShuffle(simde__m128 v) {
  return simde_mm_castsi128_ps(simde_mm_shuffle_epi32(simde_mm_castps_si128(v), kImm));
}

inline simde__m128 HizAbs(simde__m128 v) {
  return simde_mm_andnot_ps(simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))), v);
}

void Hiz83161530(PPCContext& ctx, uint8_t* base) {
  const uint32_t tiles = ctx.r3.u32, a_at = ctx.r4.u32, b_at = ctx.r5.u32;
  const simde__m128 in1 = simde_mm_load_ps(ctx.v1.f32), in2 = simde_mm_load_ps(ctx.v2.f32);
  const simde__m128 zero = simde_mm_setzero_ps(), half = simde_mm_set1_ps(0.5f), one = simde_mm_set1_ps(1.0f);
  ctx.fpscr.enableFlushMode();
  const simde__m128 p61 = HizShuffle<0x80>(in2), p60 = HizShuffle<0xD0>(in2);
  const simde__m128 a0 = ScanGuestPs(base, a_at), a1 = ScanGuestPs(base, a_at + 16), a2 = ScanGuestPs(base, a_at + 32);
  const simde__m128 b0 = ScanGuestPs(base, b_at), b1 = ScanGuestPs(base, b_at + 16), b2 = ScanGuestPs(base, b_at + 32);
  const simde__m128 na1 = simde_mm_sub_ps(zero, a1), nb1 = simde_mm_sub_ps(zero, b1);
  const simde__m128 lo = simde_mm_blend_ps(simde_mm_floor_ps(p60), simde_mm_permute_ps(simde_mm_ceil_ps(p61), 78), 3);
  const simde__m128 limit =
      simde_mm_blend_ps(HizSplatWord(base, kHizScaleB), simde_mm_permute_ps(HizSplatWord(base, kHizScaleA), 78), 3);
  const simde__m128 sa0 = simde_mm_mul_ps(a0, HizSelect(zero, half, simde_mm_cmpgt_ps(zero, a0)));
  const simde__m128 sb0 = simde_mm_mul_ps(b0, HizSelect(zero, half, simde_mm_cmpgt_ps(zero, b0)));
  const simde__m128 clamped = HizMin(HizMax(HizShuffle<0xD8>(lo), zero), limit);
  const simde__m128 da = MixAdd(simde_mm_sub_ps(zero, na1), HizSelect(half, zero, simde_mm_cmpgt_ps(zero, na1)), sa0);
  const simde__m128 db = MixAdd(simde_mm_sub_ps(zero, nb1), HizSelect(half, zero, simde_mm_cmpgt_ps(zero, nb1)), sb0);
  const simde__m128 c9 = MixSplat(clamped, 2), c8 = MixSplat(clamped, 0);
  const simde__m128i rect = rex::ppc::simde_mm_vctsxs(clamped);
  const simde__m128 ea = MixAdd(na1, c8, MixAdd(a0, c9, a2));
  const simde__m128 eb = MixAdd(nb1, c8, MixAdd(b0, c9, b2));
  const int32_t x0 = simde_mm_extract_epi32(rect, 3), x1 = simde_mm_extract_epi32(rect, 2);
  const int32_t y0 = simde_mm_extract_epi32(rect, 1), y1 = simde_mm_extract_epi32(rect, 0);
  const simde__m128 quarter = simde_mm_set1_ps(0.25f);
  const simde__m128 bias_a = ScanGuestPs(base, kHizBiasA), bias_b = ScanGuestPs(base, kHizBiasB);
  const simde__m128 edges = simde_mm_sub_ps(ea, da);
  const simde__m128 e55 = MixSplat(edges, 0), e54 = MixSplat(edges, 1), e53 = MixSplat(edges, 2);
  const simde__m128 two = simde_mm_set1_ps(2.0f);
  const simde__m128 sy = simde_mm_round_ps(simde_mm_mul_ps(p60, two), SIMDE_MM_FROUND_TO_ZERO | SIMDE_MM_FROUND_NO_EXC);
  const simde__m128 sx = simde_mm_ceil_ps(simde_mm_mul_ps(p61, two));
  const simde__m128 step11 = MixSplat(na1, 0), step9 = MixSplat(na1, 1), step12 = MixSplat(na1, 2);
  const simde__m128 step6 = MixSplat(nb1, 0), step5 = MixSplat(nb1, 1), step10 = MixSplat(nb1, 2);
  const simde__m128 row_y = simde_mm_add_ps(simde_mm_add_ps(c8, quarter), bias_a);
  const simde__m128 row_x = simde_mm_add_ps(simde_mm_add_ps(c9, quarter), bias_b);
  const simde__m128 edges2 = simde_mm_sub_ps(eb, db);
  const simde__m128 e52 = MixSplat(edges2, 0), e51 = MixSplat(edges2, 1), e50 = MixSplat(edges2, 2);
  const simde__m128 est = VrefpEst(in1);
  const simde__m128 refine = simde_mm_xor_ps(simde_mm_sub_ps(simde_mm_mul_ps(in1, est), one),
                                             simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000))));
  const simde__m128 depth = MixAdd(est, refine, est);
  const simde__m128 g29 = MixAdd(bias_a, step11, simde_mm_mul_ps(MixSplat(a0, 0), bias_b));
  const simde__m128 g28 = MixAdd(bias_a, step9, simde_mm_mul_ps(MixSplat(a0, 1), bias_b));
  const simde__m128 g31 = MixAdd(bias_a, step12, simde_mm_mul_ps(MixSplat(a0, 2), bias_b));
  const simde__m128 g8 = MixAdd(bias_a, step6, simde_mm_mul_ps(MixSplat(b0, 0), bias_b));
  const simde__m128 g13 = MixAdd(bias_a, step5, simde_mm_mul_ps(MixSplat(b0, 1), bias_b));
  const simde__m128 g0 = MixAdd(bias_a, step10, simde_mm_mul_ps(MixSplat(b0, 2), bias_b));
  const simde__m128 mid = simde_mm_mul_ps(NrFmaS(sy, half, simde_mm_mul_ps(sx, half)), half);
  const simde__m128 span = simde_mm_mul_ps(simde_mm_sub_ps(simde_mm_mul_ps(sx, half), simde_mm_mul_ps(sy, half)), half);
  const simde__m128 reach_x = MixSplat(span, 0), reach_y = MixSplat(span, 1);
  simde__m128 col = simde_mm_sub_ps(row_y, MixSplat(mid, 0));
  simde__m128 row = simde_mm_sub_ps(row_x, MixSplat(mid, 1));
  const int32_t columns = x1 - x0, rows = y1 - y0;
  if (columns > int32_t(kHizMaxColumns)) {
    __imp__sub_83161530(ctx, base);
    return;
  }
  simde__m128 column_ok[kHizMaxColumns];
  for (int32_t i = 0; i < columns; ++i) {
    column_ok[i] = simde_mm_cmpge_ps(reach_x, HizAbs(col));
    col = simde_mm_add_ps(col, one);
  }
  simde__m128 r48 = simde_mm_sub_ps(zero, g29), r47 = simde_mm_sub_ps(zero, g28), r46 = simde_mm_sub_ps(zero, g31);
  simde__m128 r45 = simde_mm_sub_ps(zero, g8), r44 = simde_mm_sub_ps(zero, g13), r43 = simde_mm_sub_ps(zero, g0);
  const simde__m128 dy42 = MixSplat(a0, 0), dy41 = MixSplat(a0, 1), dy40 = MixSplat(a0, 2);
  const simde__m128 dy39 = MixSplat(b0, 0), dy38 = MixSplat(b0, 1), dy37 = MixSplat(b0, 2);
  bool visible = false;
  uint32_t line = tiles + ((((uint32_t(y0) << 6) + uint32_t(x0)) << 4) & ~15u);
  for (int32_t y = 0; y < rows && !visible; ++y, line += 1024) {
    const simde__m128 row_ok = simde_mm_cmpge_ps(reach_y, HizAbs(row));
    if (vmaxvq_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(row_ok))) != 0) {
      simde__m128 t63 = r48, t62 = r47, t61 = r46, t60 = r45, t59 = r44, t58 = r43;
      for (int32_t i = 0; i < columns; ++i) {
        const simde__m128 tile = ScanGuestPs(base, line + 16 * uint32_t(i));
        simde__m128 m = simde_mm_and_ps(column_ok[i], row_ok);
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(e55, t63));
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(e54, t62));
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(e53, t61));
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(e52, t60));
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(e51, t59));
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(e50, t58));
        m = simde_mm_and_ps(m, simde_mm_cmpgt_ps(depth, tile));
        if (vmaxvq_u32(vreinterpretq_u32_f32(simde__m128_to_neon_f32(m))) != 0) {
          visible = true;
          break;
        }
        t63 = simde_mm_sub_ps(t63, step11);
        t62 = simde_mm_sub_ps(t62, step9);
        t61 = simde_mm_sub_ps(t61, step12);
        t60 = simde_mm_sub_ps(t60, step6);
        t59 = simde_mm_sub_ps(t59, step5);
        t58 = simde_mm_sub_ps(t58, step10);
      }
    }
    row = simde_mm_add_ps(row, one);
    r48 = simde_mm_sub_ps(r48, dy42);
    r47 = simde_mm_sub_ps(r47, dy41);
    r46 = simde_mm_sub_ps(r46, dy40);
    r45 = simde_mm_sub_ps(r45, dy39);
    r44 = simde_mm_sub_ps(r44, dy38);
    r43 = simde_mm_sub_ps(r43, dy37);
  }
  simde_mm_store_ps(ctx.v1.f32, visible ? ScanGuestPs(base, kHizVisible) : zero);
}

inline bool HizRunnable(const PPCContext& ctx) { return ((ctx.r1.u32 - 1056) & 15) == 0; }

void HizOriginal(PPCContext& ctx, uint8_t* base) { __imp__sub_83161530(ctx, base); }

bool HizSame(const PPCContext& a, const PPCContext& b) {
  return std::memcmp(a.v1.u8, b.v1.u8, 16) == 0 && a.r1.u64 == b.r1.u64;
}

}  // namespace

#endif

REX_HOOK_RAW(sub_83161530) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_hiz)) && HizRunnable(ctx)) [[likely]] {
    if (CheckNow()) [[unlikely]] {
      Differential(g_hiz, ctx, base, HizOriginal, {}, HizSame, Hiz83161530);
      return;
    }
    Hiz83161530(ctx, base);
    return;
  }
#endif
  __imp__sub_83161530(ctx, base);
}

#if defined(__aarch64__)

namespace {

inline float32x4_t PermYzxw(float32x4_t v) {
  static constexpr uint8_t kIdx[16] = {4, 5, 6, 7, 8, 9, 10, 11, 0, 1, 2, 3, 12, 13, 14, 15};
  return vreinterpretq_f32_u8(vqtbl1q_u8(vreinterpretq_u8_f32(v), vld1q_u8(kIdx)));
}

inline float32x4_t PermZxyw(float32x4_t v) {
  static constexpr uint8_t kIdx[16] = {8, 9, 10, 11, 0, 1, 2, 3, 4, 5, 6, 7, 12, 13, 14, 15};
  return vreinterpretq_f32_u8(vqtbl1q_u8(vreinterpretq_u8_f32(v), vld1q_u8(kIdx)));
}

inline float32x4_t Acos4(float32x4_t x, float32x4_t c2, float32x4_t c3, float32x4_t min_norm, float32x4_t pi) {
  const uint32x4_t sign_mask = vdupq_n_u32(0x80000000u);
  const uint32x4_t neg = vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_f32(x), 31));
  const float32x4_t ax = BlendFloat(vbicq_u32(BlendBits(x), sign_mask));
  const float32x4_t ax2 = vmulq_f32(ax, ax);
  const float32x4_t one_m_ax = vsubq_f32(vdupq_n_f32(1.0f), ax);
  const float32x4_t ax4 = vmulq_f32(ax2, ax2);
  float32x4_t p2 = MulAdd(vdupq_laneq_f32(c2, 1), ax, vdupq_laneq_f32(c2, 0));
  p2 = MulAdd(p2, ax, vdupq_laneq_f32(c2, 2));
  p2 = MulAdd(p2, ax, vdupq_laneq_f32(c2, 3));
  float32x4_t p3 = MulAdd(vdupq_laneq_f32(c3, 1), ax, vdupq_laneq_f32(c3, 0));
  p3 = MulAdd(p3, ax, vdupq_laneq_f32(c3, 2));
  p3 = MulAdd(p3, ax, vdupq_laneq_f32(c3, 3));
  const float32x4_t poly = MulAdd(p3, ax4, p2);
  const float32x4_t half = vdupq_n_f32(0.5f);
  const float32x4_t est = simde__m128_to_neon_f32(VrsqrtefpEst(simde__m128_from_neon_f32(one_m_ax)));
  const uint32x4_t ok = vcgeq_f32(one_m_ax, min_norm);
  const float32x4_t r = MulAdd(est, NrFnms(half, vmulq_f32(one_m_ax, vmulq_f32(est, est)), half), est);
  const float32x4_t s = BlendFloat(vandq_u32(ok, BlendBits(vmulq_f32(one_m_ax, r))));
  return BlendSel(vmulq_f32(s, poly), NrFnms(poly, s, pi), neg);
}

inline float32x4_t QuatMulAddBlend(float32x4_t lhs, float32x4_t rhs, float32x4_t zero) {
  static constexpr uint32_t kM11[4] = {0xFFFFFFFFu, 0u, 0xFFFFFFFFu, 0xFFFFFFFFu};
  static constexpr uint32_t kM1[4] = {0u, 0u, 0u, 0xFFFFFFFFu};
  static constexpr uint32_t kM13[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0u, 0xFFFFFFFFu};
  static constexpr uint32_t kM7[4] = {0u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
  const float32x4_t neg = vsubq_f32(zero, lhs);
  const float32x4_t l_x = BlendSel(neg, lhs, vld1q_u32(kM11));
  const float32x4_t l_w = BlendSel(neg, lhs, vld1q_u32(kM1));
  const float32x4_t l_y = BlendSel(neg, lhs, vld1q_u32(kM13));
  const float32x4_t l_z = BlendSel(neg, lhs, vld1q_u32(kM7));
  const float32x4_t r_swap32 = vrev64q_f32(rhs);
  const float32x4_t r_rev = vextq_f32(r_swap32, r_swap32, 2);
  const float32x4_t r_swap64 = vextq_f32(rhs, rhs, 2);
  const float32x4_t dx = Dot4(l_x, r_rev);
  const float32x4_t dz = Dot4(l_z, r_swap32);
  const float32x4_t dy = Dot4(l_y, r_swap64);
  const float32x4_t dw = Dot4(l_w, rhs);
  return vzip1q_f32(vzip1q_f32(dx, dz), vzip1q_f32(dy, dw));
}

struct AddBlendCounts {
  uint32_t vecs;
  uint32_t quats;
  uint32_t floats;
};

inline bool AddBlendPrepare(const PPCContext& ctx, uint8_t* base, AddBlendCounts& out) {
  const uint32_t s = ctx.r3.u32;
  const int32_t rv = int32_t(Load32(base, s + 16));
  const int32_t rq = int32_t(Load32(base, s + 20));
  const int32_t rf = int32_t(Load32(base, s + 24));
  if (rv < 0 || rq < 0 || rf < 0) return false;
  out.vecs = (uint32_t(rv) + 3u) & ~3u;
  out.quats = (uint32_t(rq) + 3u) & ~3u;
  out.floats = uint32_t((rf + 3) >> 2);
  if (out.vecs > kBlendMaxGroups * 4u || out.quats > kBlendMaxGroups * 4u || out.floats > kBlendMaxGroups)
    return false;
  const uint32_t a = Load32(base, s), b = Load32(base, s + 4), w = Load32(base, s + 8);
  const uint32_t w_base = w ? w : b;
  const uint32_t data = 16u * (out.vecs + out.quats + out.floats);
  const uint32_t weights = 4u * (out.vecs + out.quats) + 16u * out.floats;
  const uint32_t w_span = ((w_base & 15u) + weights + 15u) & ~15u;
  return Flat(a & ~15u, data) && Flat(b & ~15u, data) && Flat(w_base & ~15u, w_span);
}

void AddBlend83445690(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t st = ctx.r3.u32;
  const uint32_t n_vecs = (Load32(base, st + 16) + 3u) & ~3u;
  const uint32_t n_quats = (Load32(base, st + 20) + 3u) & ~3u;
  const uint32_t n_floats = uint32_t(int32_t(Load32(base, st + 24) + 3) >> 2);
  const uint32_t a_start = Load32(base, st);
  const uint32_t b_start = Load32(base, st + 4);
  const uint32_t w_at = Load32(base, st + 8);
  uint32_t a_ea = a_start;
  uint32_t b_ea = b_start;
  uint32_t w_ea = w_at ? w_at : b_start;
  const float32x4_t t = vdupq_n_f32(std::bit_cast<float>(rex::ppc::QuietSingleBits(Load32(base, st + 12))));
  const uint32x4_t fixed = vdupq_n_u32(Host(base, st + 28)[0] == 0 ? 0xFFFFFFFFu : 0u);
  const uint32x4_t unweighted = vdupq_n_u32(w_at == 0 ? 0xFFFFFFFFu : 0u);
  for (uint32_t i = 0; i < n_vecs; ++i, a_ea += 16, b_ea += 16, w_ea += 4) {
    const float32x4_t ws = vdupq_n_f32(std::bit_cast<float>(LvlxWord0(base, w_ea)));
    const float32x4_t wt = BlendSel(vmulq_f32(t, ws), t, unweighted);
    const float32x4_t va = BlendLoad(Host(base, a_ea & ~15u));
    const float32x4_t vb = BlendLoad(Host(base, b_ea & ~15u));
    const uint32x4_t inv_a = BlendInvalid(va);
    const uint32x4_t inv_b = BlendInvalid(vb);
    const float32x4_t sum = MulAdd(vb, wt, va);
    const float32x4_t t1 = BlendSel(sum, va, vorrq_u32(inv_b, inv_a));
    BlendStore(Host(base, a_ea & ~15u), BlendSel(t1, BlendOr(fixed, vb), inv_a));
  }
  if (n_quats) {
    const float32x4_t zero = vdupq_n_f32(0.0f);
    const float32x4_t half = vdupq_n_f32(0.5f);
    const float32x4_t one = vdupq_n_f32(1.0f);
    const float32x4_t neg_one = vdupq_n_f32(-1.0f);
    const uint32x4_t sign_mask = vdupq_n_u32(0x80000000u);
    static constexpr uint32_t kMaskW[4] = {0u, 0u, 0u, 0xFFFFFFFFu};
    const uint32x4_t mask_w = vld1q_u32(kMaskW);
    const float32x4_t eps = BlendFloat(vdupq_n_u32(13u << 26));
    const float32x4_t c2 = LoadV(base, 0x82001560u);
    const float32x4_t c3 = LoadV(base, 0x82001550u);
    const float32x4_t min_norm = LoadV(base, 0x82001480u);
    const float32x4_t s108 = LoadV(base, 0x82001540u);
    const float32x4_t s109 = LoadV(base, 0x82001530u);
    const float32x4_t s110 = LoadV(base, 0x82001510u);
    const float32x4_t s111 = LoadV(base, 0x82001520u);
    const float32x4_t s112 = LoadV(base, 0x820014F0u);
    const float32x4_t s113 = LoadV(base, 0x82001500u);
    const float32x4_t pi2_lo = LoadV(base, 0x820014E0u);
    const float32x4_t pi2_hi = LoadV(base, 0x820014D0u);
    const float32x4_t two_over_pi = LoadV(base, 0x820014B0u);
    const float32x4_t pi = LoadV(base, 0x820014C0u);
    const float32x4_t half_pi = LoadV(base, 0x8200EDA0u);
    const uint32x4_t u_zero = vdupq_n_u32(0u);
    const uint32x4_t u_one = vdupq_n_u32(1u);
    const uint32x4_t u_two = vdupq_n_u32(2u);
    const uint32x4_t u_three = vdupq_n_u32(3u);
    for (uint32_t i = 0; i < n_quats; ++i, a_ea += 16, b_ea += 16, w_ea += 4) {
      const float32x4_t ws = vdupq_n_f32(std::bit_cast<float>(LvlxWord0(base, w_ea)));
      const float32x4_t wt = BlendSel(vmulq_f32(t, ws), t, unweighted);
      const float32x4_t qb = BlendLoad(Host(base, b_ea & ~15u));
      const float32x4_t qa = BlendLoad(Host(base, a_ea & ~15u));
      const float32x4_t len2 = Dot3(qb, qb);
      const float32x4_t rsq_est = simde__m128_to_neon_f32(VrsqrtefpEst(simde__m128_from_neon_f32(len2)));
      const float32x4_t bw = vdupq_laneq_f32(qb, 3);
      const float32x4_t clamped_bw = vminq_f32(vmaxq_f32(bw, neg_one), one);
      const float32x4_t ang = Acos4(clamped_bw, c2, c3, min_norm, pi);
      const float32x4_t ang_short = BlendSel(ang, vsubq_f32(ang, pi), vcgtq_f32(ang, half_pi));
      const float32x4_t abs_wt = BlendFloat(vbicq_u32(BlendBits(wt), sign_mask));
      const float32x4_t theta = vmulq_f32(abs_wt, ang_short);
      const float32x4_t qf = vmulq_f32(theta, two_over_pi);
      const int32x4_t qi = vcvtq_s32_f32(vaddq_f32(qf, BlendSel(half, qf, sign_mask)));
      const float32x4_t q_round = vcvtq_f32_s32(qi);
      float32x4_t r = NrFnms(pi2_hi, q_round, theta);
      r = NrFnms(pi2_lo, q_round, r);
      const float32x4_t r2 = vmulq_f32(r, r);
      const float32x4_t r3 = vmulq_f32(r2, r);
      float32x4_t cv = MulAdd(s113, r2, s112);
      cv = MulAdd(r2, cv, s109);
      cv = MulAdd(r2, cv, one);
      float32x4_t sv = MulAdd(s111, r2, s110);
      sv = MulAdd(r2, sv, s108);
      sv = MulAdd(sv, r3, r);
      const uint32x4_t qm = vandq_u32(vreinterpretq_u32_s32(qi), u_three);
      const uint32x4_t qm1 = vaddq_u32(qm, u_one);
      const float32x4_t sin_raw = BlendSel(cv, sv, vceqq_u32(vandq_u32(qm, u_one), u_zero));
      const float32x4_t cos_raw = BlendSel(cv, sv, vceqq_u32(vandq_u32(qm1, u_one), u_zero));
      const float32x4_t sin_v =
          BlendSel(BlendFloat(veorq_u32(sign_mask, BlendBits(sin_raw))), sin_raw,
                   vceqq_u32(vandq_u32(qm, u_two), u_zero));
      const float32x4_t cos_v =
          BlendSel(BlendFloat(veorq_u32(sign_mask, BlendBits(cos_raw))), cos_raw,
                   vceqq_u32(vandq_u32(qm1, u_two), u_zero));
      const float32x4_t rsq =
          MulAdd(rsq_est, NrFnms(half, vmulq_f32(len2, vmulq_f32(rsq_est, rsq_est)), half), rsq_est);
      const float32x4_t scaled = BlendSel(vmulq_f32(vmulq_f32(qb, rsq), sin_v), cos_v, mask_w);
      const float32x4_t dq = BlendSel(qb, scaled, vcgtq_f32(len2, eps));
      const uint32x4_t wt_neg = vcgtq_f32(zero, wt);
      float32x4_t prod;
      if (vgetq_lane_u32(wt_neg, 0)) {
        const float32x4_t conj = BlendSel(vsubq_f32(zero, dq), dq, mask_w);
        prod = QuatMulAddBlend(conj, qa, zero);
      } else {
        prod = QuatMulAddBlend(qa, dq, zero);
      }
      const uint32x4_t inv_a = BlendInvalid(qa);
      const uint32x4_t inv_b = BlendInvalid(qb);
      const float32x4_t t1 = BlendSel(prod, qa, vorrq_u32(inv_b, inv_a));
      BlendStore(Host(base, a_ea & ~15u), BlendSel(t1, BlendOr(fixed, qb), inv_a));
    }
  }
  for (uint32_t i = 0; i < n_floats; ++i, a_ea += 16, b_ea += 16, w_ea += 16) {
    const float32x4_t vw = BlendLoad(Host(base, w_ea & ~15u));
    const float32x4_t wt = BlendSel(vmulq_f32(t, vw), t, unweighted);
    const float32x4_t va = BlendLoad(Host(base, a_ea & ~15u));
    const float32x4_t vb = BlendLoad(Host(base, b_ea & ~15u));
    const uint32x4_t inv_a = BlendInvalid(va);
    const uint32x4_t inv_b = BlendInvalid(vb);
    const float32x4_t sum = MulAdd(vb, wt, va);
    const float32x4_t t1 = BlendSel(sum, va, vorrq_u32(inv_b, inv_a));
    BlendStore(Host(base, a_ea & ~15u), BlendSel(t1, BlendOr(fixed, vb), inv_a));
  }
  MarkCards(base, a_start & ~15u, 16u * (n_vecs + n_quats + n_floats));
  ctx.r3.u64 = 1;
}

void Constraint833E8FC0(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t solver = ctx.r3.u32;
  const uint32_t idx_i = ctx.r4.u32;
  const uint32_t idx_j = ctx.r5.u32;
  const uint32_t arr = Load32(base, solver + 188);
  const uint32_t src = arr + (idx_j << 5);
  const float32x4_t v62 = LoadV(base, src);
  const float32x4_t v61 = LoadV(base, src + 16);
  const uint32_t node = Load32(base, solver + ((idx_i + 24u) << 2));
  const uint32_t p9 = node + 32;
  const uint32_t p5 = node + 48;
  const uint32_t meta = Load32(base, node + 16);
  const float32x4_t v0 = vsubq_f32(v62, LoadV(base, p9));
  float32x4_t v13 = vsubq_f32(v61, LoadV(base, p5));
  const uint8_t kind = Host(base, meta + 13)[0];
  float32x4_t out_a;
  float32x4_t out_b;
  if (kind == 0) {
    const float32x4_t zero = vdupq_n_f32(0.0f);
    const float32x4_t c0 = LoadV(base, node + 416);
    const float32x4_t c1 = LoadV(base, node + 432);
    const float32x4_t scale = vdupq_n_f32(std::bit_cast<float>(LvlxWord0(base, node + 480)));
    const float32x4_t inv = vsubq_f32(zero, vmulq_f32(vaddq_f32(Dot3(c0, v13), Dot3(c1, v0)), scale));
    out_a = MulAdd(LoadV(base, node + 384), inv, v0);
    out_b = MulAdd(LoadV(base, node + 400), inv, v13);
  } else if (kind == 1) {
    const float32x4_t v50 = LoadV(base, node + 640);
    const float32x4_t v9 = PermYzxw(v50);
    const float32x4_t v12 = PermZxyw(v50);
    v13 = MulAdd(PermYzxw(v0), v12, v13);
    v13 = NrFnms(v9, PermZxyw(v0), v13);
    const float32x4_t r0 = Dot3(v0, LoadV(base, node + 592));
    const float32x4_t r1 = Dot3(v0, LoadV(base, node + 608));
    const float32x4_t r2 = Dot3(v0, LoadV(base, node + 624));
    const float32x4_t v39 = vzip1q_f32(vzip1q_f32(r0, r2), r1);
    const float32x4_t e0 = Dot3(v13, LoadV(base, node + 496));
    const float32x4_t e1 = Dot3(v13, LoadV(base, node + 512));
    const float32x4_t e2 = Dot3(v13, LoadV(base, node + 528));
    const float32x4_t v34 = vzip1q_f32(vzip1q_f32(e0, e2), e1);
    out_a = vsubq_f32(v0, vaddq_f32(v34, v39));
    v13 = MulAdd(v9, PermZxyw(out_a), v13);
    out_b = NrFnms(PermYzxw(out_a), v12, v13);
  } else {
    const float32x4_t zero = vdupq_n_f32(0.0f);
    const float32x4_t c0 = LoadV(base, node + 416);
    const float32x4_t c1 = LoadV(base, node + 432);
    const float32x4_t scale = vdupq_n_f32(std::bit_cast<float>(LvlxWord0(base, node + 480)));
    const float32x4_t inv = vsubq_f32(zero, vmulq_f32(vaddq_f32(Dot3(c0, v13), Dot3(c1, v0)), scale));
    out_a = v0;
    out_b = MulAdd(LoadV(base, node + 400), inv, v13);
  }
  const uint32_t dst = arr + (idx_i << 5);
  StoreV(base, dst, vaddq_f32(LoadV(base, dst), out_a));
  StoreV(base, dst + 16, vaddq_f32(LoadV(base, dst + 16), out_b));
  MarkCards(base, dst & ~15u, 32);
  StoreV(base, p9, v62);
  StoreV(base, p5, v61);
  MarkCards(base, p9 & ~15u, 32);
}

}

#endif

REX_HOOK_RAW(sub_83445690) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_add_blend))) {
    AddBlendCounts n{};
    if (AddBlendPrepare(ctx, base, n)) {
      if (!CheckNow()) [[likely]] {
        AddBlend83445690(ctx, base);
        return;
      }
      const uint32_t at = Load32(base, ctx.r3.u32) & ~15u;
      const uint64_t size = 16ull * (uint64_t(n.vecs) + n.quats + n.floats);
      if (size <= (1u << 20) && Flat(at, uint32_t(size))) {
        Differential(g_add_blend, ctx, base, __imp__sub_83445690, {{at, uint32_t(size)}}, BlendSameRegs,
                     AddBlend83445690);
        return;
      }
    }
  }
#endif
  __imp__sub_83445690(ctx, base);
}

REX_HOOK_RAW(sub_833E8FC0) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_constraint))) {
    if (!CheckNow()) [[likely]] {
      Constraint833E8FC0(ctx, base);
      return;
    }
    const uint32_t solver = ctx.r3.u32;
    const uint32_t idx_i = ctx.r4.u32;
    const uint32_t dst = (Load32(base, solver + 188) + (idx_i << 5)) & ~15u;
    const uint32_t p9 = (Load32(base, solver + ((idx_i + 24u) << 2)) + 32u) & ~15u;
    if (Flat(dst, 32) && Flat(p9, 32) && !Overlap(dst, p9, 32)) {
      Differential(g_constraint, ctx, base, __imp__sub_833E8FC0, {{dst, 32}, {p9, 32}}, SameStack, Constraint833E8FC0);
      return;
    }
  }
#endif
  __imp__sub_833E8FC0(ctx, base);
}

namespace {

#if defined(__aarch64__)

constexpr uint32_t kRageState = 0x83D70000u;
constexpr uint32_t kRageTables = 0x83990000u;
constexpr uint32_t kRageCode = 0x832B0000u;
constexpr uint32_t kFrustumTest = kRageCode - 592u;
constexpr uint32_t kMeshDraw = kRageCode + 8880u;

enum RageStateOffset : uint32_t {
  kForcedMaterial = 5964,
  kDevice = 7308,
  kPassIndex = 7316,
  kTextures = 7328,
  kDefaultTechnique = 7726,
  kSamplerStates = 7728,
  kTechnique = 7804,
  kCullOff = 7836,
  kSamplerCells = 7868,
  kPass = 9436,
  kVertexShader = 9440,
  kSamplerRecords = 9452,
  kAlphaRef = 9485,
  kAlphaRefSaved = 9486,
  kRasterizerSaved = 9516,
  kBlendFactor = 9540,
  kStencilRefSaved = 9548,
  kStencilRef = 9549,
  kStateDirty = 9550,
  kDepthSaved = 9552,
  kRasterizer = 9568,
  kSampleMask = 9572,
  kBlendFactorSaved = 9576,
  kBlendSaved = 9580,
  kRestoreStates = 9594,
  kDepth = 9612,
  kSampleMaskSaved = 9620,
  kBlend = 9624,
  kTechniqueSlot = 9632,
  kViewport = 10052,
  kAppliedStatesEnd = 10104,
};

enum RageTableOffset : uint32_t {
  kCullTest = 14592,
  kForcedTechnique = 14608,
  kPixelShader = 16364,
  kNoTexture = 31664,
};

enum DeviceOffset : uint32_t {
  kVertexPending = 0,
  kPixelPending = 8,
  kFetchPending = 24,
  kFetchConstants = 1152,
  kAnisotropy = 10864,
  kFilterBits = 10890,
  kDeviceWritten = 10922,
  kDeviceChecked = 14336,
};

constexpr uint32_t kFilterSteps = 0x820B5430u;
constexpr uint32_t kVertexBank = 120;
constexpr uint32_t kPixelBank = 376;
constexpr uint32_t kMaxInputs = 96;
constexpr uint64_t kTopBit = 1ull << 63;

inline uint16_t Rd16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return __builtin_bswap16(v);
}

inline uint32_t RawRd32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}

inline uint64_t RawRd64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}

inline uint32_t Rd32(const uint8_t* p) { return __builtin_bswap32(RawRd32(p)); }

inline void RawWr32(uint8_t* p, uint32_t v) { std::memcpy(p, &v, 4); }

inline void RawWr64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }

inline void Wr32(uint8_t* p, uint32_t v) { RawWr32(p, __builtin_bswap32(v)); }

inline void Wr16(uint8_t* p, uint32_t v) {
  const uint16_t be = __builtin_bswap16(uint16_t(v));
  std::memcpy(p, &be, 2);
}

inline void Or64(uint8_t* p, uint64_t bits) { RawWr64(p, RawRd64(p) | __builtin_bswap64(bits)); }

inline void Ahead(const uint8_t* p) { __builtin_prefetch(p); }

inline void AheadInputs(const uint8_t* table) {
  Ahead(table);
  Ahead(table + 64);
}

inline void CopyVectors(uint8_t* to, const uint8_t* from, uint32_t n) {
  for (; n >= 2; n -= 2, to += 32, from += 32) {
    const uint8x16_t a = vld1q_u8(from), b = vld1q_u8(from + 16);
    vst1q_u8(to, a);
    vst1q_u8(to + 16, b);
  }
  if (n) vst1q_u8(to, vld1q_u8(from));
}

inline uint64_t ConstantBits(uint32_t first_register, uint32_t count) {
  const uint32_t first = first_register >> 2;
  const uint32_t more = ((first_register + count - 1u) >> 2) - first;
  return uint64_t(INT64_MIN >> ((more & 64) ? 63u : (more & 63))) >> first;
}

inline uint64_t StoreConstants(uint8_t* base, uint32_t device, uint32_t bank, uint32_t first, const uint8_t* from,
                               uint32_t count) {
  const uint64_t bits = ConstantBits(first, count);
  uint8_t* to = Host(base, (device + ((first + bank) << 4)) & ~15u);
  if (REXCVAR_GET(gtav_nr_d3d_consts_changed) && count && first + count <= 256 && !(device & 15))
    return bits & ~StoreChangedGroups(to, from, first, count);
  CopyVectors(to, from, count);
  return bits;
}

inline uint64_t FetchBit(uint32_t sampler) {
  const uint32_t at = (sampler + 32) & 127;
  return at & 64 ? 0 : kTopBit >> at;
}

inline void MarkDevice(uint8_t* base, uint32_t device) {
  const uint32_t pages = (((device & 4095) + kDeviceWritten - 1) >> 12) + 1;
  if (RawRd64(base + (device >> 12)) << (64 - 8 * pages)) [[unlikely]]
    rex::memory::MarkStoreCardsAt(base, device, kDeviceWritten);
}

struct ShaderInput {
  const uint8_t* at;
  uint32_t entry;
};

struct DevicePending {
  uint64_t constants = 0;
  uint64_t fetches = 0;
};

template <uint32_t Pending>
inline void FlushPending(uint8_t* d, DevicePending& pending) {
  if (pending.constants) Or64(d + Pending, pending.constants);
  if (pending.fetches) Or64(d + kFetchPending, pending.fetches);
  pending = {};
}

inline void SetDeviceArgs(PPCContext& ctx, uint32_t device, uint32_t r4, uint32_t r5) {
  ctx.r3.u64 = device;
  ctx.r4.u64 = r4;
  ctx.r5.u64 = r5;
}

inline void FilterFetchWords(uint8_t* base, uint8_t* d, uint32_t sampler, uint64_t lo, uint64_t hi) {
  const uint32_t mag = uint32_t(lo & 0xFF), min = uint32_t(lo >> 8 & 0xFF), mip = uint32_t(lo >> 16 & 3);
  const uint32_t u = uint32_t(lo >> 24 & 7), v = uint32_t(lo >> 32 & 7), w = uint32_t(lo >> 40 & 7);
  const uint32_t steps = uint32_t(lo >> 48 & 0xFF);
  const bool mag_aniso = mag == 4, min_aniso = min == 4;
  const uint32_t mag_bits = mag_aniso ? 1 : mag, min_bits = min_aniso ? 1 : min;
  const uint32_t aniso = mag_aniso || min_aniso ? Rd32(base + kFilterSteps + 4 * steps) : 0;
  const uint32_t w0 = u << 10 | v << 13 | w << 16;
  const uint32_t w3 = (min_bits & 3) << 19 | (mag_bits & 3) << 21 | mip << 23 | (aniso & 7) << 25;
  const uint32_t w4 = uint32_t(mag_aniso) << 11 | uint32_t(min_aniso) << 10 | (mag_bits & 1) << 1 | (min_bits & 1);
  const uint32_t w5 = uint32_t((lo >> 56) != 0) | uint32_t(hi & 1) << 2;
  constexpr uint64_t kKeep01 = uint64_t(__builtin_bswap32(~0x7FC00u)) | uint64_t(__builtin_bswap32(~0x800u)) << 32;
  constexpr uint64_t kKeep23 = 0xFFFFFFFFull | uint64_t(__builtin_bswap32(~0xFF80000u)) << 32;
  constexpr uint64_t kKeep45 = uint64_t(__builtin_bswap32(~0xC03u)) | uint64_t(__builtin_bswap32(~7u)) << 32;
  uint8_t* f = d + kFetchConstants + 24 * sampler;
  RawWr64(f, (RawRd64(f) & kKeep01) | __builtin_bswap32(w0));
  RawWr64(f + 8, (RawRd64(f + 8) & kKeep23) | uint64_t(__builtin_bswap32(w3)) << 32);
  RawWr64(f + 16, (RawRd64(f + 16) & kKeep45) | __builtin_bswap32(w4) | uint64_t(__builtin_bswap32(w5)) << 32);
  d[kAnisotropy + sampler] = uint8_t(steps);
  d[kFilterBits + sampler] &= 0xFB;
}

template <uint32_t Pending>
inline void BindTexture(PPCContext& ctx, uint8_t* base, uint32_t device, uint8_t* d, uint32_t sampler,
                        uint32_t texture, uint32_t state, DevicePending& pending) {
  uint8_t* g = base + kRageState;
  uint8_t* bound = g + kTextures + 4 * sampler;
  const uint32_t before = Rd32(bound);
  const uint64_t bit = FetchBit(sampler);
  if (!texture && !before) return;
  if (texture != before) {
    Wr32(bound, texture);
    FlushPending<Pending>(d, pending);
    SetDeviceArgs(ctx, device, sampler, texture ? texture : kRageTables + kNoTexture);
    ctx.r6.u64 = bit;
    sub_8380A8D0(ctx, base);
    if (!texture) return;
  }
  Wr16(g + kSamplerStates + 2 * sampler, state);
  const uint8_t* record = Host(base, Rd32(g + kSamplerRecords) + (state << 4));
  const uint64_t lo = RawRd64(record), hi = RawRd64(record + 8);
  FilterFetchWords(base, d, sampler, lo, hi);
  pending.fetches |= bit;
  uint8_t* cells = g + kSamplerCells + 60 * sampler;
  const uint32_t lod_bias = uint32_t(hi >> 32);
  if (RawRd32(cells) != lod_bias) [[unlikely]] {
    RawWr32(cells, lod_bias);
    FlushPending<Pending>(d, pending);
    SetDeviceArgs(ctx, device, sampler, __builtin_bswap32(lod_bias));
    sub_83806720(ctx, base);
  }
  const uint32_t max_level = uint32_t(hi >> 24 & 0xFF);
  if (Rd32(cells + 4) != max_level) [[unlikely]] {
    Wr32(cells + 4, max_level);
    FlushPending<Pending>(d, pending);
    SetDeviceArgs(ctx, device, sampler, max_level);
    sub_838067C0(ctx, base);
  }
  const uint32_t tri = uint32_t(hi >> 8 & 0xFF);
  if (Rd32(cells + 12) != tri) [[unlikely]] {
    Wr32(cells + 12, tri);
    uint8_t* w5 = d + kFetchConstants + 24 * sampler + 20;
    Wr32(w5, (Rd32(w5) & ~0x18u) | (tri & 3) << 3);
  }
  const uint32_t min_level = uint32_t(hi >> 16 & 0xFF);
  if (Rd32(cells + 16) != min_level) [[unlikely]] {
    Wr32(cells + 16, min_level);
    FlushPending<Pending>(d, pending);
    SetDeviceArgs(ctx, device, sampler, min_level);
    sub_83806840(ctx, base);
  }
}

template <uint32_t Pending, uint32_t Bank, uint32_t FirstSampler>
inline void BindInputs(PPCContext& ctx, uint8_t* base, uint32_t device, uint8_t* d, const ShaderInput* inputs,
                       uint32_t n) {
  DevicePending pending;
  for (uint32_t i = 0; i < n; ++i) {
    const ShaderInput& in = inputs[i];
    const uint32_t count = in.entry & 0xFF, slot = in.entry >> 8 & 0xFF;
    if (count) {
      pending.constants |= StoreConstants(base, device, Bank, slot, in.at, count);
    } else {
      BindTexture<Pending>(ctx, base, device, d, slot + FirstSampler, in.at ? Rd32(in.at) : 0, in.entry >> 16 & 0xFF,
                           pending);
    }
  }
  FlushPending<Pending>(d, pending);
}

inline void FindInputs(uint8_t* base, const uint8_t* table, const uint8_t* order, ShaderInput* inputs, uint32_t n) {
  for (uint32_t i = 0; i < n; ++i) {
    const uint64_t entry = RawRd64(table + uint32_t(Rd32(order + 4 * i) << 3));
    const uint32_t data = __builtin_bswap32(uint32_t(entry >> 32));
    const uint8_t* at = nullptr;
    if (entry & 0xFF) {
      at = Host(base, data);
    } else if (data) {
      const uint32_t object = Rd32(Host(base, data));
      if (object) at = Host(base, object) + 40;
    }
    Ahead(at);
    inputs[i].at = at;
    inputs[i].entry = uint32_t(entry);
  }
}

inline void BindBlend(uint8_t* g, uint32_t blend, uint32_t factor, uint32_t mask, uint32_t alpha_ref) {
  if (Rd32(g + kBlend) == blend && Rd32(g + kBlendFactor) == factor && Rd32(g + kSampleMask) == mask &&
      g[kAlphaRef] == alpha_ref)
    return;
  Wr32(g + kBlend, blend);
  Wr32(g + kBlendFactor, factor);
  Wr32(g + kSampleMask, mask);
  g[kAlphaRef] = uint8_t(alpha_ref);
  g[kStateDirty] |= 4;
}

inline void BindPassStates(uint8_t* g, const uint8_t* pass) {
  const uint32_t rasterizer = pass[2], old_rasterizer = Rd32(g + kRasterizer);
  if (old_rasterizer != rasterizer) {
    Wr32(g + kRasterizerSaved, rasterizer ? old_rasterizer : 0);
    if (rasterizer) {
      Wr32(g + kRasterizer, rasterizer);
      g[kStateDirty] |= 2;
    }
  }
  const uint32_t depth = pass[3], old_depth = Rd32(g + kDepth);
  const uint8_t stencil_ref = pass[6], old_stencil_ref = g[kStencilRef];
  if (old_depth != depth || old_stencil_ref != stencil_ref) {
    Wr32(g + kDepthSaved, depth ? old_depth : 0);
    if (depth) {
      g[kStencilRefSaved] = old_stencil_ref;
      Wr32(g + kDepth, depth);
      g[kStencilRef] = stencil_ref;
      g[kStateDirty] |= 1;
    }
  }
  const uint32_t blend = pass[4], old_blend = Rd32(g + kBlend);
  const uint8_t alpha_ref = pass[5], old_alpha_ref = g[kAlphaRef];
  if (old_blend != blend || old_alpha_ref != alpha_ref) {
    Wr32(g + kBlendSaved, blend ? old_blend : 0);
    if (blend) {
      const uint32_t factor = Rd32(g + kBlendFactor), mask = Rd32(g + kSampleMask);
      Wr32(g + kBlendFactorSaved, factor);
      g[kAlphaRefSaved] = old_alpha_ref;
      Wr32(g + kSampleMaskSaved, mask);
      BindBlend(g, blend, factor, mask, alpha_ref);
    }
  }
}

inline void RestorePassStates(uint8_t* g) {
  if (const uint32_t rasterizer = Rd32(g + kRasterizerSaved)) {
    if (Rd32(g + kRasterizer) != rasterizer) {
      Wr32(g + kRasterizer, rasterizer);
      g[kStateDirty] |= 2;
    }
    Wr32(g + kRasterizerSaved, 0);
  }
  if (const uint32_t depth = Rd32(g + kDepthSaved)) {
    const uint8_t stencil_ref = g[kStencilRefSaved];
    if (Rd32(g + kDepth) != depth || g[kStencilRef] != stencil_ref) {
      g[kStencilRef] = stencil_ref;
      Wr32(g + kDepth, depth);
      g[kStateDirty] |= 1;
    }
    Wr32(g + kDepthSaved, 0);
  }
  if (const uint32_t blend = Rd32(g + kBlendSaved)) {
    BindBlend(g, blend, Rd32(g + kBlendFactorSaved), Rd32(g + kSampleMaskSaved), g[kAlphaRefSaved]);
    Wr32(g + kBlendSaved, 0);
  }
}

inline bool PassFits(uint8_t* base, uint32_t vertex, uint32_t pixel) {
  return Rd16(Host(base, vertex) + 12) <= kMaxInputs && Rd16(Host(base, pixel) + 12) <= kMaxInputs;
}

bool BindPass(PPCContext& ctx, uint8_t* base, uint32_t pass, uint32_t vertex, uint32_t pixel, uint32_t material) {
  const uint8_t* vs = Host(base, vertex);
  const uint8_t* ps = Host(base, pixel);
  Ahead(ps + 8);
  const uint32_t vs_count = Rd16(vs + 12);
  const uint8_t* vs_order = Host(base, Rd32(vs + 8));
  Ahead(vs_order);
  const uint32_t ps_count = Rd16(ps + 12);
  if (vs_count > kMaxInputs || ps_count > kMaxInputs) return false;
  const uint8_t* ps_order = Host(base, Rd32(ps + 8));
  Ahead(ps_order);
  const uint8_t* table = Host(base, Rd32(Host(base, material)));
  uint8_t* g = base + kRageState;
  BindPassStates(g, Host(base, pass));
  ShaderInput vs_inputs[kMaxInputs], ps_inputs[kMaxInputs];
  FindInputs(base, table, vs_order, vs_inputs, vs_count);
  FindInputs(base, table, ps_order, ps_inputs, ps_count);
  const uint32_t device = Rd32(g + kDevice);
  uint8_t* d = Host(base, device);
  BindInputs<kVertexPending, kVertexBank, 16>(ctx, base, device, d, vs_inputs, vs_count);
  const uint32_t vertex_shader = Rd32(vs + 16);
  if (Rd32(g + kVertexShader) != vertex_shader) {
    Wr32(g + kVertexShader, vertex_shader);
    ctx.r3.u64 = device;
    ctx.r4.u64 = vertex_shader;
    sub_83812398(ctx, base);
  }
  if (const uint32_t literals = Rd32(vs + 28)) {
    Or64(d + kVertexPending, StoreConstants(base, device, kVertexBank, vs[24], Host(base, literals), vs[25]));
  }
  BindInputs<kPixelPending, kPixelBank, 0>(ctx, base, device, d, ps_inputs, ps_count);
  MarkDevice(base, device);
  const uint32_t pixel_shader = Rd32(ps + 16);
  uint8_t* bound_pixel_shader = base + kRageTables + kPixelShader;
  if (Rd32(bound_pixel_shader) != pixel_shader) {
    Wr32(bound_pixel_shader, pixel_shader);
    ctx.r3.u64 = device;
    ctx.r4.u64 = pixel_shader;
    sub_83812190(ctx, base);
  }
  return true;
}

void BindPass832C54F8(PPCContext& ctx, uint8_t* base) {
  BindPass(ctx, base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
}

struct MatrixRows {
  float32x4_t r[4];
};

inline MatrixRows LoadRows(const uint8_t* p) {
  return {{BeFloats(vld1q_u8(p)), BeFloats(vld1q_u8(p + 16)), BeFloats(vld1q_u8(p + 32)), BeFloats(vld1q_u8(p + 48))}};
}

inline void StoreRows(uint8_t* p, const MatrixRows& m) {
  for (uint32_t i = 0; i < 4; ++i) vst1q_u8(p + 16 * i, FloatsBe(m.r[i]));
}

inline float32x4_t RowTimes(float32x4_t v, const MatrixRows& m) {
  const float32x4_t zw = vaddq_f32(vmulq_laneq_f32(m.r[3], v, 3), vmulq_laneq_f32(m.r[2], v, 2));
  const float32x4_t xy = vaddq_f32(vmulq_laneq_f32(m.r[1], v, 1), vmulq_laneq_f32(m.r[0], v, 0));
  return vaddq_f32(zw, xy);
}

inline MatrixRows RowsTimes(const MatrixRows& a, const MatrixRows& m) {
  return {{RowTimes(a.r[0], m), RowTimes(a.r[1], m), RowTimes(a.r[2], m), RowTimes(a.r[3], m)}};
}

void Viewport832BC380(PPCContext& ctx, uint8_t* base) {
  ctx.fpscr.enableFlushMode();
  const uint32_t viewport = ctx.r3.u32;
  uint8_t* v = Host(base, viewport & ~15u);
  const MatrixRows world = LoadRows(v);
  const MatrixRows world_view = RowsTimes(world, LoadRows(v + 256));
  StoreRows(v + 64, world_view);
  const MatrixRows world_view_projection = RowsTimes(world_view, LoadRows(v + 320));
  StoreRows(v + 128, world_view_projection);
  StoreRows(v + 384, RowsTimes(world_view_projection, LoadRows(v + 448)));
  StoreRows(v + 512, RowsTimes(world, LoadRows(v + 688)));
  banjo::hot::Card(base, (viewport & ~15u) + 64, 512);
  uint8_t* g = base + kRageState;
  if (Rd32(g + kViewport) != viewport) return;
  const uint32_t device = Rd32(g + kDevice);
  uint8_t* d = Host(base, device);
  const uint8_t* from = Host(base, viewport);
  Or64(d + kVertexPending, StoreConstants(base, device, kVertexBank, 0, from, 16));
  Or64(d + kPixelPending, StoreConstants(base, device, kPixelBank, 0, from, 16));
  MarkDevice(base, device);
}

struct PassEvent {
  uint32_t pass, vertex, pixel, material;
  std::array<uint8_t, kTechniqueSlot + 4 - kPass> states;
  std::array<uint8_t, 12> technique;

  bool operator==(const PassEvent&) const = default;
};

struct SubmitEvent {
  uint32_t material, model, index, restore;

  bool operator==(const SubmitEvent&) const = default;
};

struct SubmitTrace {
  std::vector<PassEvent>* passes = nullptr;
  std::vector<SubmitEvent>* submits = nullptr;
};

thread_local SubmitTrace t_submit_trace;

inline bool Checking() { return REXCVAR_GET(gtav_nr_check) > 0; }

void NotePass(uint8_t* base, uint32_t pass, uint32_t vertex, uint32_t pixel, uint32_t material) {
  if (!t_submit_trace.passes) return;
  const uint8_t* g = base + kRageState;
  PassEvent e{pass, vertex, pixel, material, {}, {}};
  std::memcpy(e.states.data(), g + kPass, e.states.size());
  std::memset(e.states.data() + (kSamplerRecords + 12 - kPass), 0, 4);
  std::memcpy(e.technique.data(), g + kPassIndex, 4);
  std::memcpy(e.technique.data() + 4, g + kTechnique, 4);
  t_submit_trace.passes->push_back(e);
}

inline void DrawMesh(PPCContext& ctx, uint8_t* base, uint32_t mesh) {
  ctx.r3.u64 = mesh;
  const uint32_t draw = Rd32(Host(base, Rd32(Host(base, mesh))) + 4);
  if (draw == kMeshDraw) [[likely]]
    sub_832B22B0(ctx, base);
  else
    rex::runtime::ResolveIndirectFunction(draw)(ctx, base);
}

struct NextMaterial {
  const uint8_t* material = nullptr;
  const uint8_t* effect = nullptr;
  const uint8_t* technique = nullptr;
  const uint8_t* pass = nullptr;
};

template <bool Dry>
void Submit(PPCContext& ctx, uint8_t* base, uint32_t material, const uint8_t* model, uint32_t index, bool restore,
            NextMaterial next) {
  uint8_t* g = base + kRageState;
  const uint8_t* m = Host(base, material);
  const uint32_t forced = Rd32(base + kRageTables + kForcedTechnique);
  const uint32_t technique_index = forced == 0xFFFFFFFFu ? g[kDefaultTechnique] : forced;
  const uint32_t slot_offset = (technique_index + 20) << 1;
  AheadInputs(Host(base, Rd32(m)));
  const uint32_t mesh_cell = Rd32(model + 4) + (index << 2);
  Ahead(Host(base, mesh_cell));
  const uint32_t effect = Rd32(m + 4);
  const uint32_t slot = Host(base, effect + slot_offset)[0];
  Wr32(g + kTechniqueSlot, slot);
  if (slot) {
    const uint32_t technique = Rd32(Host(base, effect)) + (slot << 4) - 16;
    Wr32(g + kTechnique, technique);
    const uint32_t passes = Rd16(Host(base, technique) + 12);
    g[kRestoreStates] = restore || passes > 1;
    if (next.material) {
      AheadInputs(Host(base, Rd32(next.material)));
      next.effect = Host(base, Rd32(next.material + 4));
      Ahead(next.effect);
      Ahead(next.effect + slot_offset);
    }
    for (uint32_t i = 0; i < passes; ++i) {
      const uint32_t bound_effect = Rd32(m + 4);
      const uint8_t* e = Host(base, bound_effect);
      const uint32_t pass = Rd32(Host(base, Rd32(g + kTechnique)) + 8) + (i << 3);
      const uint8_t* p = Host(base, pass);
      Wr32(g + kPassIndex, i);
      Wr32(g + kPass, pass);
      const uint32_t vertex = Rd32(e + 24) + (uint32_t(p[0]) << 5);
      const uint32_t pixel = Rd32(e + 32) + 24u * p[1];
      const uint32_t mesh = Rd32(Host(base, mesh_cell));
      Ahead(Host(base, mesh));
      if constexpr (Dry) NotePass(base, pass, vertex, pixel, material);
      if (!BindPass(ctx, base, pass, vertex, pixel, material)) [[unlikely]] {
        ctx.r3.u64 = pass;
        ctx.r4.u64 = vertex;
        ctx.r5.u64 = pixel;
        ctx.r6.u64 = material;
        __imp__sub_832C54F8(ctx, base);
      }
      if (next.effect && !next.technique) {
        const uint32_t next_slot = next.effect[slot_offset];
        if (next_slot) {
          next.technique = Host(base, Rd32(next.effect) + (next_slot << 4) - 16);
          Ahead(next.technique);
        }
      }
      if constexpr (Dry) {
        if (g[kStateDirty]) {
          sub_832BFA28(ctx, base);
        }
      } else {
        DrawMesh(ctx, base, mesh);
      }
      if (next.technique && !next.pass) {
        next.pass = Host(base, Rd32(next.technique + 8));
        Ahead(next.pass);
      }
      if (g[kRestoreStates]) RestorePassStates(g);
      Wr32(g + kPass, 0);
    }
  }
  Wr32(g + kTechnique, 0);
}

struct FrustumPlanes {
  float32x4_t x, y, z, w;
  uint32x4_t x_negative, y_negative, z_negative;
};

inline FrustumPlanes LoadPlanes(uint8_t* base) {
  const uint8_t* p = Host(base, (Rd32(base + kRageState + kViewport) + 512) & ~15u);
  const float32x4_t zero = vdupq_n_f32(0.0f);
  FrustumPlanes f;
  f.x = BeFloats(vld1q_u8(p));
  f.y = BeFloats(vld1q_u8(p + 16));
  f.z = BeFloats(vld1q_u8(p + 32));
  f.w = BeFloats(vld1q_u8(p + 48));
  f.x_negative = vcgtq_f32(zero, f.x);
  f.y_negative = vcgtq_f32(zero, f.y);
  f.z_negative = vcgtq_f32(zero, f.z);
  return f;
}

inline uint32_t BoxInFrustum(const FrustumPlanes& f, const uint8_t* box) {
  const float32x4_t lo = BeFloats(vld1q_u8(box)), hi = BeFloats(vld1q_u8(box + 16));
  const float32x4_t lo_x = vdupq_laneq_f32(lo, 0), lo_y = vdupq_laneq_f32(lo, 1), lo_z = vdupq_laneq_f32(lo, 2);
  const float32x4_t hi_x = vdupq_laneq_f32(hi, 0), hi_y = vdupq_laneq_f32(hi, 1), hi_z = vdupq_laneq_f32(hi, 2);
  const auto distance = [&](float32x4_t x, float32x4_t y, float32x4_t z) {
    return NrFma(x, f.x, NrFma(y, f.y, NrFma(z, f.z, f.w)));
  };
  const float32x4_t far_corner = distance(vbslq_f32(f.x_negative, lo_x, hi_x), vbslq_f32(f.y_negative, lo_y, hi_y),
                                          vbslq_f32(f.z_negative, lo_z, hi_z));
  const float32x4_t near_corner = distance(vbslq_f32(f.x_negative, hi_x, lo_x), vbslq_f32(f.y_negative, hi_y, lo_y),
                                           vbslq_f32(f.z_negative, hi_z, lo_z));
  const float32x4_t zero = vdupq_n_f32(0.0f);
  return uint32_t(vmaxvq_u32(vcgtq_f32(zero, far_corner)) == 0) +
         uint32_t(vmaxvq_u32(vcgtq_f32(zero, near_corner)) == 0);
}

template <class SubmitFn>
inline void WalkModel(PPCContext& ctx, uint8_t* base, const uint8_t* model, const uint8_t* group, uint32_t mask,
                      SubmitFn submit) {
  const uint32_t buckets = mask >> 8;
  if (!(model[24] & buckets)) return;
  const uint8_t* g = base + kRageState;
  const uint32_t boxes = Rd32(model + 12);
  const uint8_t* order = Host(base, Rd32(model + 16));
  const uint8_t* materials = Host(base, Rd32(group + 8));
  Ahead(order);
  Ahead(materials);
  uint32_t test = !Rd32(g + kCullOff) && boxes ? Rd32(base + kRageTables + kCullTest) : 0;
  const bool frustum = test == kFrustumTest;
  FrustumPlanes planes;
  if (frustum) {
    Ahead(Host(base, boxes));
    ctx.fpscr.enableFlushMode();
    planes = LoadPlanes(base);
  }
  const auto visible_box = [&](uint32_t box) -> uint32_t {
    if (frustum) [[likely]] {
      ctx.fpscr.enableFlushMode();
      return BoxInFrustum(planes, Host(base, box & ~15u));
    }
    ctx.r3.u64 = box;
    rex::runtime::ResolveIndirectFunction(test)(ctx, base);
    return ctx.r3.u32;
  };
  if (test) {
    const uint32_t seen = visible_box(boxes);
    if (!seen) return;
    if (seen == 2) test = 0;
  }
  uint32_t forced = Rd32(g + kForcedMaterial);
  uint32_t forced_mask = 0xFFFFFFFFu;
  if (forced) {
    const uint8_t* f = Host(base, forced);
    if (!(f[25] & 16)) forced_mask = Rd32(f + 20);
  }
  const auto listed = [&](uint32_t i) { return Rd32(materials + 4u * Rd16(order + 2 * i)); };
  const auto wanted = [&](uint32_t i) {
    const uint32_t m = forced_mask != 0xFFFFFFFFu ? forced_mask : Rd32(Host(base, listed(i)) + 20);
    return ((m >> 8) & buckets) && (m & mask & 0xFF);
  };
  uint32_t count = Rd16(model + 26);
  if (count == 1) {
    if (wanted(0)) submit(forced ? forced : listed(0), 0u, true, NextMaterial{});
    return;
  }
  uint32_t visible = test ? visible_box(boxes + 32) : 1;
  for (uint32_t i = 0; i < count; ++i) {
    const bool last = i + 1 >= count;
    const uint32_t current = visible;
    visible = test ? visible_box(boxes + 64 + 32 * i) : 1;
    if (test) forced = Rd32(g + kForcedMaterial);
    NextMaterial next;
    if (!last && !forced && visible) {
      next.material = Host(base, listed(i + 1));
      Ahead(next.material);
    }
    if (current && wanted(i)) {
      const uint32_t material = forced ? forced : listed(i);
      const auto effect_id = [&](uint32_t at) { return Rd32(Host(base, Rd32(Host(base, at) + 4)) + 204); };
      const bool same_effect = forced || (!last && visible && effect_id(material) == effect_id(listed(i + 1)));
      submit(material, i, i + 1 == count || !same_effect, next);
      forced = Rd32(g + kForcedMaterial);
    }
    count = Rd16(model + 26);
  }
}

void DrawModel832B26C8(PPCContext& ctx, uint8_t* base) {
  const uint8_t* model = Host(base, ctx.r3.u32);
  WalkModel(ctx, base, model, Host(base, ctx.r4.u32), ctx.r5.u32,
            [&](uint32_t material, uint32_t index, bool restore, const NextMaterial& next) {
              Submit<false>(ctx, base, material, model, index, restore, next);
            });
}

std::vector<Region> SubmitRegions(uint8_t* base) {
  return {{Rd32(base + kRageState + kDevice), kDeviceChecked},
          {kRageState + kDevice, kAppliedStatesEnd - kDevice},
          {kRageTables + kPixelShader, 4}};
}

void CheckSubmit(PPCContext& ctx, uint8_t* base) {
  thread_local std::vector<uint8_t> before, after;
  std::vector<PassEvent> mine, theirs;
  const std::vector<Region> regions = SubmitRegions(base);
  const auto copy = [&](std::vector<uint8_t>& to) {
    to.clear();
    for (const Region& r : regions) to.insert(to.end(), Host(base, r.addr), Host(base, r.addr) + r.size);
  };
  copy(before);
  PPCContext dry = ctx;
  t_submit_trace.passes = &mine;
  const auto t0 = Clock::now();
  Submit<true>(dry, base, ctx.r3.u32, Host(base, ctx.r4.u32), ctx.r5.u32, ctx.r7.u8 != 0, NextMaterial{});
  const auto t1 = Clock::now();
  uint8_t* g = base + kRageState;
  after.assign(g + kPass, g + kTechniqueSlot + 4);
  const uint32_t technique = Rd32(g + kTechnique);
  size_t o = 0;
  for (const Region& r : regions) {
    std::memcpy(Host(base, r.addr), before.data() + o, r.size);
    o += r.size;
  }
  t_submit_trace.passes = &theirs;
  const auto t2 = Clock::now();
  __imp__sub_832B0DD0(ctx, base);
  const auto t3 = Clock::now();
  t_submit_trace.passes = nullptr;
  std::string what;
  if (mine != theirs) {
    what = fmt::format("passes {} and {}", theirs.size(), mine.size());
    for (size_t i = 0; i < std::min(mine.size(), theirs.size()); ++i)
      if (mine[i] != theirs[i]) {
        what += fmt::format(" | pass {}: {:08X}/{:08X} {:08X}/{:08X} {:08X}/{:08X} {:08X}/{:08X}", i, theirs[i].pass,
                            mine[i].pass, theirs[i].vertex, mine[i].vertex, theirs[i].pixel, mine[i].pixel,
                            theirs[i].material, mine[i].material);
        for (size_t k = 0; k < mine[i].states.size(); ++k)
          if (mine[i].states[k] != theirs[i].states[k])
            what += fmt::format(" +{} {:02X}/{:02X}", kPass + k, theirs[i].states[k], mine[i].states[k]);
        break;
      }
  }
  std::memset(after.data() + (kSamplerRecords + 12 - kPass), 0, 4);
  for (size_t k = 0; k < after.size(); ++k) {
    const uint32_t at = uint32_t(kPass + k);
    if (at >= kSamplerRecords + 12 && at < kSamplerRecords + 16) continue;
    if (g[at] != after[k]) what += fmt::format(" | end +{} {:02X}/{:02X}", at, g[at], after[k]);
  }
  if (Rd32(g + kTechnique) != technique) what += " | end technique";
  Record(g_submit, what.empty(), true, Ns(t0, t1), Ns(t2, t3), what);
}

void CheckDrawModel(PPCContext& ctx, uint8_t* base) {
  std::vector<SubmitEvent> mine, theirs;
  PPCContext dry = ctx;
  const uint32_t model = ctx.r3.u32;
  const auto t0 = Clock::now();
  WalkModel(dry, base, Host(base, model), Host(base, ctx.r4.u32), ctx.r5.u32,
            [&](uint32_t material, uint32_t index, bool restore, const NextMaterial&) {
              mine.push_back({material, model, index, restore});
            });
  const auto t1 = Clock::now();
  t_submit_trace.submits = &theirs;
  const auto t2 = Clock::now();
  __imp__sub_832B26C8(ctx, base);
  const auto t3 = Clock::now();
  t_submit_trace.submits = nullptr;
  if (!Checking()) return;
  std::string what;
  if (mine != theirs) {
    what = fmt::format("model {:08X} submits {} and {}", model, theirs.size(), mine.size());
    for (size_t i = 0; i < std::min(mine.size(), theirs.size()); ++i)
      if (mine[i] != theirs[i]) {
        what += fmt::format(" | {}: {:08X}/{:08X} index {}/{} restore {}/{}", i, theirs[i].material, mine[i].material,
                            theirs[i].index, mine[i].index, theirs[i].restore, mine[i].restore);
        break;
      }
  }
  Record(g_model, what.empty(), true, Ns(t0, t1), Ns(t2, t3), what);
}

#endif

}  // namespace

REX_HOOK_RAW(sub_832C54F8) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_bind_pass))) {
    if (Checking()) [[unlikely]] {
      NotePass(base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32);
      if (CheckNow() && PassFits(base, ctx.r4.u32, ctx.r5.u32)) {
        Differential(g_bind_pass, ctx, base, __imp__sub_832C54F8, SubmitRegions(base), SameStack, BindPass832C54F8);
        return;
      }
    }
    if (BindPass(ctx, base, ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32)) return;
  }
#endif
  __imp__sub_832C54F8(ctx, base);
}

REX_HOOK_RAW(sub_832BC380) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_viewport))) {
    if (!CheckNow()) [[likely]] {
      Viewport832BC380(ctx, base);
      return;
    }
    std::vector<Region> regions{{ctx.r3.u32 & ~15u, 576}};
    if (Rd32(base + kRageState + kViewport) == ctx.r3.u32)
      regions.push_back({Rd32(base + kRageState + kDevice), kDeviceChecked});
    Differential(g_viewport, ctx, base, __imp__sub_832BC380, regions, SameStack, Viewport832BC380);
    return;
  }
#endif
  __imp__sub_832BC380(ctx, base);
}

REX_HOOK_RAW(sub_832B0DD0) {
#if defined(__aarch64__)
  if (Checking() && t_submit_trace.submits) [[unlikely]]
    t_submit_trace.submits->push_back({ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r7.u8 != 0});
  if (Enabled(REXCVAR_GET(gtav_nr_submit)) && Enabled(REXCVAR_GET(gtav_nr_bind_pass))) {
    if (CheckNow()) [[unlikely]] {
      CheckSubmit(ctx, base);
      return;
    }
    Submit<false>(ctx, base, ctx.r3.u32, Host(base, ctx.r4.u32), ctx.r5.u32, ctx.r7.u8 != 0, NextMaterial{});
    return;
  }
#endif
  __imp__sub_832B0DD0(ctx, base);
}

REX_HOOK_RAW(sub_832B26C8) {
#if defined(__aarch64__)
  if (Enabled(REXCVAR_GET(gtav_nr_draw_model)) && Enabled(REXCVAR_GET(gtav_nr_submit)) &&
      Enabled(REXCVAR_GET(gtav_nr_bind_pass))) {
    if (Checking()) [[unlikely]] {
      CheckDrawModel(ctx, base);
      return;
    }
    DrawModel832B26C8(ctx, base);
    return;
  }
#endif
  __imp__sub_832B26C8(ctx, base);
}

REXCVAR_DEFINE_BOOL(gtav_ptx_collision_skip, true, "GTAV",
                    "Particle collision: a particle whose sweep crosses no nearby polygon's plane (the game's own first "
                    "rejections, in the same arithmetic) skips the game's polygon tests, which change nothing for it; "
                    "any other particle runs them as before");
REXCVAR_DEFINE_INT32(gtav_ptx_trace_us, 0, "GTAV",
                     "Diagnostics: time every particle emitter update and the collision updates inside it, and log each "
                     "emitter update longer than this many microseconds with its thread as [ptx-trace] (0 = off)");
REXCVAR_DEFINE_INT32(gtav_ptx_polygon_check, 0, "GTAV",
                     "Every Nth particle polygon test the quick test answers also runs the game's own test on a copy "
                     "of the registers and compares the answers; logged every 10 s as [ptx-polygon] (0 = off)");
REXCVAR_DEFINE_INT32(gtav_ptx_collision_check, 0, "GTAV",
                     "Every Nth particle collision update runs the quick decision and then the game's own update, and "
                     "compares the particle's bytes before and after; logged every 10 s as [ptx-collision] (0 = off)");

namespace gtav::ptx {
namespace {
std::atomic<uint64_t> g_ptx_checks{0}, g_ptx_skips{0}, g_ptx_changed{0}, g_ptx_mismatches{0}, g_ptx_fast_ns{0},
    g_ptx_original_ns{0};
std::mutex g_ptx_log_mutex;
std::chrono::steady_clock::time_point g_ptx_log_at = std::chrono::steady_clock::now();
}  // namespace

void NoteCollisionCheck(bool skipped, bool changed, uint64_t fast_ns, uint64_t original_ns) {
  g_ptx_checks.fetch_add(1, std::memory_order_relaxed);
  g_ptx_fast_ns.fetch_add(fast_ns, std::memory_order_relaxed);
  g_ptx_original_ns.fetch_add(original_ns, std::memory_order_relaxed);
  if (skipped) g_ptx_skips.fetch_add(1, std::memory_order_relaxed);
  if (changed) g_ptx_changed.fetch_add(1, std::memory_order_relaxed);
  if (skipped && changed && g_ptx_mismatches.fetch_add(1, std::memory_order_relaxed) < 16)
    REXLOG_WARN("[ptx-collision] MISMATCH: the quick decision skipped a particle the game's update changed");
  std::unique_lock lock(g_ptx_log_mutex, std::try_to_lock);
  if (!lock.owns_lock()) return;
  const auto now = std::chrono::steady_clock::now();
  if (now - g_ptx_log_at < std::chrono::seconds(10)) return;
  g_ptx_log_at = now;
  const uint64_t n = g_ptx_checks.load(std::memory_order_relaxed);
  if (!n) return;
  REXLOG_INFO("[ptx-collision] {} checked: {} skipped, {} changed by the game, {} skipped yet changed (mismatches); "
              "quick {:.0f} ns, game {:.0f} ns a call",
              n, g_ptx_skips.load(std::memory_order_relaxed), g_ptx_changed.load(std::memory_order_relaxed),
              g_ptx_mismatches.load(std::memory_order_relaxed),
              double(g_ptx_fast_ns.load(std::memory_order_relaxed)) / double(n),
              double(g_ptx_original_ns.load(std::memory_order_relaxed)) / double(n));
}

void NotePolygonCheck(bool miss, bool original_miss) {
  static std::atomic<uint64_t> checks{0}, misses{0}, original_misses{0}, wrong{0};
  static std::mutex log_mutex;
  static std::chrono::steady_clock::time_point log_at = std::chrono::steady_clock::now();
  checks.fetch_add(1, std::memory_order_relaxed);
  if (miss) misses.fetch_add(1, std::memory_order_relaxed);
  if (original_miss) original_misses.fetch_add(1, std::memory_order_relaxed);
  if (miss && !original_miss && wrong.fetch_add(1, std::memory_order_relaxed) < 16)
    REXLOG_WARN("[ptx-polygon] MISMATCH: the quick test called a polygon missed that the game's test hit");
  std::unique_lock lock(log_mutex, std::try_to_lock);
  if (!lock.owns_lock()) return;
  const auto now = std::chrono::steady_clock::now();
  if (now - log_at < std::chrono::seconds(10)) return;
  log_at = now;
  REXLOG_INFO("[ptx-polygon] {} checked: quick miss {}, game miss {}, mismatches {}", checks.load(), misses.load(),
              original_misses.load(), wrong.load());
}

void NoteEmitter(uint32_t emitter, uint64_t ns, uint64_t collision_ns, uint32_t calls, uint32_t skipped) {
  static std::atomic<uint64_t> logged{0};
  if (ns < uint64_t(REXCVAR_GET(gtav_ptx_trace_us)) * 1000) return;
  if (logged.fetch_add(1, std::memory_order_relaxed) >= 4000) return;
  const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
  REXLOG_INFO("[ptx-trace] emitter {:08X} on {}: {} us, collision {} us in {} updates ({} skipped)", emitter,
              thread ? thread->thread_name() : std::string("?"), ns / 1000, collision_ns / 1000, calls, skipped);
}

}  // namespace gtav::ptx
