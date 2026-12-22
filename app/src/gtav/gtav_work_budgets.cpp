#include "gtav_work_budgets.h"

#include "gtav_cutscene.h"
#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>

REXCVAR_DEFINE_INT32(gtav_ped_full_updates, 0, "GTAV",
                     "The game's own update spreading for people beyond 10, 25 and 45 m (14, 10 and 6 updates a "
                     "second) starts when more of them than this would update in one frame, outside cutscenes; 0 = as "
                     "the game (35)")
    .range(0, 35);
REXCVAR_DEFINE_INT32(gtav_vehicle_budget_percent, 100, "GTAV",
                     "How many cars get full physics, simpler physics and AI every frame, in percent of the game's "
                     "10, 20 and 14; the nearest ones come first")
    .range(30, 100);
REXCVAR_DEFINE_INT32(gtav_engine_sounds_percent, 100, "GTAV",
                     "How many cars get the detailed engine sounds, in percent of the game's 5 and 8")
    .range(30, 100);
REXCVAR_DEFINE_DOUBLE(gtav_reflection_near_m, 0.0, "GTAV",
                      "Farthest detailed objects in the reflection map, in metres, outside cutscenes; 0 = as the game");
REXCVAR_DEFINE_DOUBLE(gtav_reflection_far_m, 0.0, "GTAV",
                      "Farthest silhouettes in the reflection map, in metres, outside cutscenes; 0 = as the game");
REXCVAR_DEFINE_INT32(gtav_small_props, 0, "GTAV",
                     "SET_INSTANCE_PRIORITY_HINT for the map's optional small objects when no script sets one: 0 = as "
                     "the game, 1 = without the least important, 2 = only the required ones")
    .range(0, 2);
REXCVAR_DEFINE_BOOL(gtav_full_details, false, "GTAV",
                    "The pause menu's full shadows, reflections and small props: the far sun shadow cascade and the "
                    "reflection map every frame, the reflection map's distances and the map's optional small objects as "
                    "the game has them. false: gtav_shadow_cascade3_every, gtav_reflection_every, "
                    "gtav_reflection_near_m, gtav_reflection_far_m and gtav_small_props as set");
REXCVAR_DEFINE_BOOL(gtav_diag_scene, false, "GTAV",
                    "Every 10 s: people and cars, time in cutscenes by the game's three flags, time with the reduced "
                    "draw distance; and each change of a cutscene flag");

REX_EXTERN(__imp__sub_82D850E8);
REX_EXTERN(__imp__sub_82ED1BD8);
REX_EXTERN(sub_82C88CD0);

namespace gtav {
namespace {

using script::Load32;
using script::Store32;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kPedUpdateLimit = 0x8390D2E0u;
constexpr uint32_t kPedCount = 0x83AAECB4u;
constexpr uint32_t kPedRecords = kPedCount - 4u;
constexpr uint32_t kPedRecordSize = 16;
constexpr uint32_t kPedRecordRange = 12;
constexpr uint32_t kPedStep = 3117;
constexpr uint32_t kPedUpdateLevels = 0x8390D2BCu;
constexpr uint32_t kVehicleCount = 0x83BA7BCCu;
constexpr uint32_t kVehicleBudgets[3] = {0x83BA7BD0u, 0x83BA7BD4u, 0x83BA7BD8u};
constexpr uint32_t kGameVehicleBudgets[3] = {10, 20, 14};
constexpr uint32_t kEngineBudgets[2] = {0x838EC12Cu, 0x838ECD64u};
constexpr uint32_t kGameEngineBudgets[2] = {5, 8};
constexpr uint32_t kInstanceHint = 0x83B4F728u;
constexpr uint32_t kReflectionNear = 338u * 4u;
constexpr uint32_t kReflectionFar = 340u * 4u;
constexpr float kGamePedLimit = 35.0f;

std::atomic<uint64_t> g_frame{0};
bool g_reduced_distance = false;

uint32_t Share(uint32_t value, int32_t percent) { return std::max(1u, (value * uint32_t(percent) + 50u) / 100u); }

void ApplyPeds(uint8_t* base, bool cutscene) {
  const int32_t key = cutscene ? 0 : REXCVAR_GET(gtav_ped_full_updates);
  const uint32_t want = script::F(key > 0 ? float(key) : kGamePedLimit);
  if (Load32(base, kPedUpdateLimit) != want) Store32(base, kPedUpdateLimit, want);
}

void ApplyEngineSounds(uint8_t* base, bool cutscene) {
  const int32_t percent = cutscene ? 100 : REXCVAR_GET(gtav_engine_sounds_percent);
  for (int i = 0; i < 2; ++i) {
    const uint32_t want = Share(kGameEngineBudgets[i], percent);
    if (Load32(base, kEngineBudgets[i]) != want) Store32(base, kEngineBudgets[i], want);
  }
}

void ApplySmallProps(PPCContext& ctx, uint8_t* base, Clock::time_point now) {
  static uint32_t applied = 0;
  static Clock::time_point next{};
  const uint32_t want = REXCVAR_GET(gtav_full_details) ? 0u : uint32_t(REXCVAR_GET(gtav_small_props));
  if (!want && !applied) return;
  if (want == applied && now < next) return;
  next = now + std::chrono::seconds(2);
  const uint32_t hint = Load32(base, kInstanceHint);
  if (hint != 0 && hint != applied) return;
  if (hint != want) script::Call(ctx, base, sub_82C88CD0, {want});
  applied = want;
}

void ClampDistance(uint8_t* base, uint32_t at, float limit) {
  if (limit <= 0.0f) return;
  const float value = std::bit_cast<float>(Load32(base, at));
  if (value > limit) Store32(base, at, script::F(limit));
}

struct Average {
  uint64_t sum = 0, n = 0;
  uint32_t max = 0;
  void Add(uint32_t v) { sum += v, ++n, max = std::max(max, v); }
  double Mean() const { return n ? double(sum) / double(n) : 0.0; }
};

struct PedSteps {
  static constexpr float kBands[3] = {10.0f, 25.0f, 45.0f};
  static constexpr double kRates[3] = {14.0, 10.0, 6.0};
  static constexpr double kFps[4] = {30.0, 27.0, 24.0, 20.0};
  uint64_t frames = 0;
  uint64_t people[4] = {};
  uint64_t every_frame[4] = {};
  double updates = 0.0;
  double at_fps[4] = {};

  static double Step(double fps, int band) {
    return band == 0 ? 1.0 : std::max(1.0, std::floor(fps / kRates[band - 1] + 0.5));
  }

  void Add(const uint8_t* base) {
    ++frames;
    const uint32_t records = Load32(base, kPedRecords);
    const uint32_t count = uint32_t(base[kPedCount]) << 8 | base[kPedCount + 1];
    const bool spread = Load32(base, kPedUpdateLevels) > 1;
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t record = records + i * kPedRecordSize;
      const uint32_t ped = Load32(base, record);
      if (!ped) continue;
      const float range = std::bit_cast<float>(Load32(base, record + kPedRecordRange));
      const uint32_t step = std::max(1u, uint32_t(base[ped + kPedStep]) >> 1);
      int band = 0;
      while (band < 3 && range >= kBands[band]) ++band;
      const bool forced = spread && step == 1;
      ++people[band];
      every_frame[band] += step == 1;
      updates += 1.0 / step;
      for (int k = 0; k < 4; ++k) at_fps[k] += forced ? 1.0 : 1.0 / Step(kFps[k], band);
    }
  }

  void Report() {
    const double n = frames ? double(frames) : 1.0;
    REXLOG_INFO("[people] {} frames: updates a frame {:.2f}; people nearer than 10 m {:.1f}, 25 m {:.1f}, 45 m {:.1f}, farther "
                "{:.1f}, of them updated every frame {:.1f}, {:.1f}, {:.1f}, {:.1f}; updates a frame at 30 fps {:.2f}, 27 fps "
                "{:.2f}, 24 fps {:.2f}, 20 fps {:.2f}",
                frames, updates / n, people[0] / n, people[1] / n, people[2] / n, people[3] / n, every_frame[0] / n,
                every_frame[1] / n, every_frame[2] / n, every_frame[3] / n, at_fps[0] / n, at_fps[1] / n, at_fps[2] / n,
                at_fps[3] / n);
    *this = {};
  }
};

void Diagnose(const uint8_t* base, Clock::time_point now) {
  static Clock::time_point last{}, report{};
  static Average peds, cars, levels;
  static PedSteps steps;
  static double playing = 0, loaded = 0, running = 0, reduced = 0;
  static int flags_before = -1;
  const bool p = CutscenePlaying(base), l = CutsceneFlag(base, kCutsceneLoadedFlag),
             r = CutsceneFlag(base, kCutsceneRunningFlag);
  const int flags = int(p) | int(l) << 1 | int(r) << 2;
  if (flags != flags_before) {
    flags_before = flags;
    REXLOG_INFO("[scene] cutscene playing {}, loaded {}, running {}", p, l, r);
  }
  if (last == Clock::time_point{}) last = report = now;
  const double dt = std::chrono::duration<double>(now - last).count();
  last = now;
  playing += p ? dt : 0, loaded += l ? dt : 0, running += r ? dt : 0, reduced += g_reduced_distance ? dt : 0;
  peds.Add(uint32_t(base[kPedCount]) << 8 | base[kPedCount + 1]);
  cars.Add(Load32(base, kVehicleCount));
  levels.Add(Load32(base, kPedUpdateLevels));
  steps.Add(base);
  const double s = std::chrono::duration<double>(now - report).count();
  if (s < 10.0) return;
  REXLOG_INFO("[scene] {:.1f} s: people {:.1f} (max {}, update rates {:.1f}), cars {:.1f} (max {}), cutscene playing {:.1f} s, loaded "
              "{:.1f} s, running {:.1f} s, reduced draw distance {:.1f} s",
              s, peds.Mean(), peds.max, levels.Mean(), cars.Mean(), cars.max, playing, loaded, running, reduced);
  steps.Report();
  peds = cars = levels = {};
  playing = loaded = running = reduced = 0;
  report = now;
}

}

void ApplyWorkBudgets(PPCContext& ctx, uint8_t* base) {
  const auto now = Clock::now();
  const bool cutscene = CutscenePlaying(base);
  ApplyPeds(base, cutscene);
  ApplyEngineSounds(base, cutscene);
  ApplySmallProps(ctx, base, now);
  if (REXCVAR_GET(gtav_diag_scene)) Diagnose(base, now);
}

void NoteDrawDistance(bool reduced) { g_reduced_distance = reduced; }

void NextFrame() { g_frame.fetch_add(1, std::memory_order_relaxed); }

uint64_t FrameIndex() { return g_frame.load(std::memory_order_relaxed); }

}

REX_HOOK_RAW(sub_82D850E8) {
  __imp__sub_82D850E8(ctx, base);
  const int32_t percent = REXCVAR_GET(gtav_vehicle_budget_percent);
  if (percent >= 100 || gtav::CutscenePlaying(base)) return;
  for (int i = 0; i < 3; ++i)
    if (gtav::Load32(base, gtav::kVehicleBudgets[i]) != gtav::kGameVehicleBudgets[i]) return;
  for (int i = 0; i < 3; ++i)
    gtav::Store32(base, gtav::kVehicleBudgets[i], gtav::Share(gtav::kGameVehicleBudgets[i], percent));
}

REX_HOOK_RAW(sub_82ED1BD8) {
  const uint32_t keyframe = ctx.r4.u32;
  __imp__sub_82ED1BD8(ctx, base);
  if (gtav::CutscenePlaying(base) || REXCVAR_GET(gtav_full_details)) return;
  gtav::ClampDistance(base, keyframe + gtav::kReflectionNear, float(REXCVAR_GET(gtav_reflection_near_m)));
  gtav::ClampDistance(base, keyframe + gtav::kReflectionFar, float(REXCVAR_GET(gtav_reflection_far_m)));
}
