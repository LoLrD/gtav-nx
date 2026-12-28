#include "gtav_cards.h"
#include "gtav_cutscene.h"
#include "gtav_work_budgets.h"
#include "renut_engine/gpu/backend/texture_shot.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

REXCVAR_DEFINE_INT32(gtav_shadow_cascade3_every, 1, "GTAV",
                     "Update sun shadow cascade 3 every Nth frame outside cutscenes; 1 = every frame");
REXCVAR_DEFINE_INT32(gtav_reflection_every, 1, "GTAV",
                     "Update reflection cube and paraboloid map every Nth frame outside cutscenes; 1 = every frame");

REXCVAR_DEFINE_DOUBLE(gtav_reflection_clearance_m, 10.0, "GTAV",
                      "How far over a wall or a post under the camera the reflections are seen from, in metres, never higher "
                      "than the camera. The game leaves 5 cm, and on the console the road's reflections went dark while the "
                      "camera passed over a post. 0: as in the game")
    .range(0.0, 100.0);

REXCVAR_DEFINE_INT32(gtav_diag_reflection_shot, 0, "GTAV",
                     "Diagnostics: each new number other than 0 writes reflections/shot_<number>.bin next to the game once: the "
                     "reflection map and cube as the GPU has them, where they are seen from, the camera and the surface under it")
    .range(0, 9999);

REXCVAR_DECLARE(bool, gtav_full_details);

REX_EXTERN(__imp__sub_827173C0);
REX_EXTERN(__imp__sub_82748ED8);
REX_EXTERN(__imp__sub_82751A40);
REX_EXTERN(__imp__sub_8274E840);
REX_EXTERN(__imp__sub_82719C48);

namespace {

using gtav::MarkCards;

constexpr uint32_t kCsmBase = 0x83AEA730u;
constexpr uint32_t kCascade3Center = 4176u;
constexpr uint32_t kReflParaboloidCb = 0x8270B048u;
constexpr uint32_t kReflectionHeight = 0x83B25AD8u, kCameraHeight = 0x83AEACE8u;
constexpr uint32_t kReflectionCenter = 0x83B25AD0u, kCamera = 0x83AEACE0u;
constexpr uint32_t kReflectionMap = 0x83AB9EE0u, kReflectionCube = 0x83AB9EECu, kTargetTexture = 88u;
constexpr uint32_t kRayHitBelowStack = 880u;

inline uint32_t LoadBe32(const uint8_t* base, uint32_t ea) {
  uint32_t v;
  std::memcpy(&v, base + ea, 4);
  return __builtin_bswap32(v);
}

inline void StoreBe32(uint8_t* base, uint32_t ea, uint32_t v) {
  v = __builtin_bswap32(v);
  std::memcpy(base + ea, &v, 4);
  MarkCards(base, ea, 4);
}

constexpr uint32_t kCascadePhase = 0;
constexpr uint32_t kReflectionPhase = 1;

bool SkipThisFrame(int32_t every, uint32_t phase, uint32_t& age) {
  const uint32_t n = uint32_t(every);
  if (gtav::FrameIndex() % n == phase % n) return false;
  return ++age < 2 * n;
}

float LoadBeF32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return std::bit_cast<float>(__builtin_bswap32(v));
}

void StoreBeF32(uint8_t* p, float f) {
  const uint32_t v = __builtin_bswap32(std::bit_cast<uint32_t>(f));
  std::memcpy(p, &v, 4);
}

void TurnOffsetWithSun(const uint8_t* old_axes, const uint8_t* new_axes, const uint8_t* old_center,
                       const uint8_t* scale, uint8_t* offset) {
  double world[3]{};
  for (int k = 0; k < 3; ++k)
    for (int i = 0; i < 3; ++i) world[k] += double(LoadBeF32(old_center + 4 * i)) * LoadBeF32(old_axes + 16 * k + 4 * i);
  for (int i = 0; i < 3; ++i) {
    double center = 0.0;
    for (int k = 0; k < 3; ++k) center += world[k] * LoadBeF32(new_axes + 16 * k + 4 * i);
    const double moved = (double(LoadBeF32(old_center + 4 * i)) - center) * LoadBeF32(scale + 4 * i);
    StoreBeF32(offset + 4 * i, float(LoadBeF32(offset + 4 * i) + moved));
  }
}

float MaxFloatDiffBe(const uint8_t* a, const uint8_t* b, uint32_t count) {
  float m = 0.0f;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t ua, ub;
    std::memcpy(&ua, a + i * 4u, 4);
    std::memcpy(&ub, b + i * 4u, 4);
    ua = __builtin_bswap32(ua);
    ub = __builtin_bswap32(ub);
    float fa, fb;
    std::memcpy(&fa, &ua, 4);
    std::memcpy(&fb, &ub, 4);
    m = std::max(m, std::fabs(fa - fb));
  }
  return m;
}

uint32_t g_c3_age = 0;
uint64_t g_c3_full_frame = 0;
bool g_c3_valid = false;
uint8_t g_c3_sun_rot[48]{};
uint8_t g_c3_scale[16]{};
uint8_t g_c3_offset[16]{};
uint8_t g_c3_center[16]{};

uint32_t g_refl_age = 0;
uint64_t g_refl_full_frame = 0;
bool g_refl_primed = false;
thread_local bool t_skip_reflection = false;

std::atomic<uint64_t> g_c3_full{0};
std::atomic<uint64_t> g_c3_skipped{0};
std::atomic<uint64_t> g_refl_full{0};
std::atomic<uint64_t> g_refl_skipped{0};
std::atomic<uint64_t> g_both_full{0};

void MaybeLogStats() {
  static auto next = std::chrono::steady_clock::now() + std::chrono::seconds(10);
  const auto now = std::chrono::steady_clock::now();
  if (now < next) return;
  next = now + std::chrono::seconds(10);
  const uint64_t cf = g_c3_full.exchange(0, std::memory_order_relaxed);
  const uint64_t cs = g_c3_skipped.exchange(0, std::memory_order_relaxed);
  const uint64_t rf = g_refl_full.exchange(0, std::memory_order_relaxed);
  const uint64_t rs = g_refl_skipped.exchange(0, std::memory_order_relaxed);
  const uint64_t both = g_both_full.exchange(0, std::memory_order_relaxed);
  if (cs || rs) {
    REXLOG_INFO("[render-rates] cascade3 {} full {} skipped, reflection {} full {} skipped, both full {}", cf, cs, rf,
                rs, both);
  }
}

std::string Place(const uint8_t* p) { return fmt::format("{:.3f} {:.3f} {:.3f}", LoadBeF32(p), LoadBeF32(p + 4), LoadBeF32(p + 8)); }

void SaveReflections(const uint8_t* base, const uint8_t* surface, float game_height) {
  static int32_t saved = 0;
  const int32_t number = REXCVAR_GET(gtav_diag_reflection_shot);
  if (number == std::exchange(saved, number) || number == 0) return;
  renut::gpu::SaveTextures(
      fmt::format("reflections/shot_{}.bin", number),
      fmt::format("number {}\ncenter {}\ngame_height {:.3f}\nsurface {}\ncamera {}\nclearance {}\n", number, Place(base + kReflectionCenter),
                  game_height, Place(surface), Place(base + kCamera), REXCVAR_GET(gtav_reflection_clearance_m)),
      {LoadBe32(base, LoadBe32(base, kReflectionMap) + kTargetTexture), LoadBe32(base, LoadBe32(base, kReflectionCube) + kTargetTexture)});
}

}

REX_HOOK_RAW(sub_82748ED8) {
  const int32_t every = REXCVAR_GET(gtav_full_details) ? 1 : REXCVAR_GET(gtav_shadow_cascade3_every);
  if (every <= 1) {
    g_c3_valid = false;
    __imp__sub_82748ED8(ctx, base);
    return;
  }
  const uint32_t slot = LoadBe32(base, kCsmBase + 20832u) ^ 1u;
  const uint32_t r29 = kCsmBase + 3040u + slot * 4752u;
  const uint32_t phase = ctx.r3.u32;
  const bool enabled =
      int32_t(LoadBe32(base, phase + 20u)) != -1 && base[kCsmBase + 2209u] != 0 && base[kCsmBase + 2211u] == 0;
  const uint32_t num_cascades = LoadBe32(base, r29 + 4720u);
  const uint32_t draw_limit = LoadBe32(base, kCsmBase + 2692u);
  if (!enabled || gtav::CutscenePlaying(base) || num_cascades != 4u || draw_limit < 4u) {
    g_c3_valid = false;
    __imp__sub_82748ED8(ctx, base);
    return;
  }
  const uint8_t* cur_rot = base + r29 + 80u;
  const uint8_t* cur_scale = base + r29 + 192u;
  const uint8_t* cur_offset = base + r29 + 256u;
  const bool continuous = g_c3_valid && MaxFloatDiffBe(cur_rot, g_c3_sun_rot, 12) < 0.002f &&
                          MaxFloatDiffBe(cur_scale, g_c3_scale, 4) < 0.02f &&
                          MaxFloatDiffBe(cur_offset, g_c3_offset, 4) < 0.25f;
  const bool skip = continuous && SkipThisFrame(every, kCascadePhase, g_c3_age);
  if (!skip) {
    std::memcpy(g_c3_sun_rot, cur_rot, sizeof(g_c3_sun_rot));
    std::memcpy(g_c3_scale, cur_scale, sizeof(g_c3_scale));
    std::memcpy(g_c3_offset, cur_offset, sizeof(g_c3_offset));
    std::memcpy(g_c3_center, base + r29 + kCascade3Center, sizeof(g_c3_center));
    g_c3_valid = true;
    g_c3_age = 0;
    g_c3_full_frame = gtav::FrameIndex();
    if (g_refl_full_frame == g_c3_full_frame) g_both_full.fetch_add(1, std::memory_order_relaxed);
    g_c3_full.fetch_add(1, std::memory_order_relaxed);
    MaybeLogStats();
    __imp__sub_82748ED8(ctx, base);
    return;
  }
  std::memcpy(base + r29 + 192u, g_c3_scale, 16);
  uint8_t offset[16];
  std::memcpy(offset, g_c3_offset, sizeof(offset));
  TurnOffsetWithSun(g_c3_sun_rot, cur_rot, g_c3_center, g_c3_scale, offset);
  std::memcpy(base + r29 + 256u, offset, 16);
  MarkCards(base, r29 + 192u, 80);
  StoreBe32(base, r29 + 4720u, 3u);
  g_c3_skipped.fetch_add(1, std::memory_order_relaxed);
  MaybeLogStats();
  __imp__sub_82748ED8(ctx, base);
  StoreBe32(base, r29 + 4720u, num_cascades);
}

REX_HOOK_RAW(sub_827173C0) {
  uint8_t* const hit = base + ctx.r1.u32 - kRayHitBelowStack;
  std::memset(hit, 0, 3 * sizeof(float));
  __imp__sub_827173C0(ctx, base);
  const float clearance = float(REXCVAR_GET(gtav_reflection_clearance_m));
  const float x = LoadBeF32(hit), y = LoadBeF32(hit + 4), top = LoadBeF32(hit + 8), height = LoadBeF32(base + kReflectionHeight);
  if (clearance > 0.0f && (x != 0.0f || y != 0.0f))
    StoreBeF32(base + kReflectionHeight, std::max(height, std::min(LoadBeF32(base + kCameraHeight), top + clearance)));
  SaveReflections(base, hit, height);
}

REX_HOOK_RAW(sub_82751A40) {
  const int32_t every = REXCVAR_GET(gtav_full_details) ? 1 : REXCVAR_GET(gtav_reflection_every);
  if (every <= 1) {
    g_refl_primed = false;
    t_skip_reflection = false;
    __imp__sub_82751A40(ctx, base);
    return;
  }
  const uint32_t phase = ctx.r3.u32;
  const bool frozen = base[0x83AC9ECEu] != 0 && LoadBe32(base, 0x839164D8u) == 0;
  const uint32_t viewport_obj = LoadBe32(base, phase + 996u);
  const bool active = !frozen && int32_t(LoadBe32(base, phase + 20u)) != -1 && viewport_obj != 0 &&
                      (base[viewport_obj + 1172u] & 0x80u) != 0;
  if (!active || gtav::CutscenePlaying(base)) {
    g_refl_primed = false;
    t_skip_reflection = false;
    __imp__sub_82751A40(ctx, base);
    return;
  }
  if (g_refl_primed && SkipThisFrame(every, kReflectionPhase, g_refl_age)) {
    t_skip_reflection = true;
    g_refl_skipped.fetch_add(1, std::memory_order_relaxed);
  } else {
    g_refl_primed = true;
    g_refl_age = 0;
    g_refl_full_frame = gtav::FrameIndex();
    if (g_c3_full_frame == g_refl_full_frame) g_both_full.fetch_add(1, std::memory_order_relaxed);
    t_skip_reflection = false;
    g_refl_full.fetch_add(1, std::memory_order_relaxed);
  }
  MaybeLogStats();
  __imp__sub_82751A40(ctx, base);
  t_skip_reflection = false;
}

REX_HOOK_RAW(sub_8274E840) {
  if (t_skip_reflection) return;
  __imp__sub_8274E840(ctx, base);
}

REX_HOOK_RAW(sub_82719C48) {
  if (t_skip_reflection && ctx.r3.u32 == kReflParaboloidCb) return;
  __imp__sub_82719C48(ctx, base);
}
