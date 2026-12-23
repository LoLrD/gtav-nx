#include "game_menu.h"
#include "gtav_frame_log.h"
#include "gtav_gyro.h"
#include "gtav_script_call.h"
#include "gtav_settings.h"
#include "gtav_thread_roles.h"
#include "gtav_work_budgets.h"
#include "menu/game_menu.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/platform.h>
#include <rex/ppc.h>

#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>

REXCVAR_DEFINE_BOOL(gtav_audio_unsync_at_30, false, "GTAV",
                    "Set the game's own no-audio-sync byte (83D0D4CD) each frame: the audio update (sub_831D8A68) "
                    "then stops polling for the audio engine's next 16 ms frame, which held every frame to 32 or "
                    "48 ms and to the audio engine's pace. The game's 30 fps limiter stays. Above 30 fps it is always set");
REXCVAR_DEFINE_BOOL(gtav_above_30, true, "GTAV",
                    "With frame_cap above 30 or Off and no frame generation: the physics of a frame advance by its own "
                    "time (near 60 fps every other frame advanced twice, cars drove about 50 % faster), the game's and "
                    "the scripts' clocks keep the parts of a millisecond they dropped, and the radar's zoom moves. "
                    "false: as the game has them. At 30 fps nothing changes");
REXCVAR_DECLARE(int32_t, gtav_frame_generation);

namespace {

using gtav::script::Load32;
using gtav::script::Store32;

constexpr uint32_t kAudioSyncTimedOut = 0x83D0D4CD;
constexpr uint32_t kAudioPassesAhead = 2;
constexpr uint32_t kFrameRefreshes = 0x8391D9D4;
constexpr uint32_t kGameFrameRefreshes = 2;

constexpr uint32_t kPhysicsSteps = 0x8390639C;
constexpr uint32_t kFrameTime = 0x83DDDC2C;
constexpr uint32_t kOneStepBelow = 0x8208EF98;

constexpr uint32_t kGameClock = 0x83DDDBE8;
constexpr uint32_t kClocks[] = {0x83DDDB40, 0x83DDDBB0, 0x83DDDBCC, kGameClock, 0x83DDDC04, 0x83DDDC20, 0x83DDDC5C, 0x83DDDC7C};
constexpr uint32_t kClockFrames = 4, kClockStep = 12;

constexpr uint32_t kScriptsPaused = 0x83DDD629, kTimersWhilePaused = 0x839C784C;
constexpr uint32_t kTimerA = 28, kTimerB = 32;

constexpr uint32_t kRadarUpdated = 0x839FF0D4;
constexpr uint32_t kRadarStepMs = 25;

struct ClockState {
  uint32_t time, frames;
};

std::atomic<bool> g_cap_lifted{false};
std::atomic<bool> g_above_30{false};
std::atomic<uint32_t> g_script_ms{0};

float LoadFloat(const uint8_t* base, uint32_t at) { return std::bit_cast<float>(Load32(base, at)); }

void StoreChanged(uint8_t* base, uint32_t at, uint32_t value) {
  if (Load32(base, at) != value) Store32(base, at, value);
}

void ApplyFrameCap(uint8_t* base) {
  const bool above = !gtav::settings::CapWithin30() && REXCVAR_GET(gtav_frame_generation) == 0;
  StoreChanged(base, kFrameRefreshes, above ? 0 : kGameFrameRefreshes);
  if (above || REXCVAR_GET(gtav_audio_unsync_at_30)) base[kAudioSyncTimedOut] = 1;
  g_cap_lifted.store(above, std::memory_order_relaxed);
  g_above_30.store(above && REXCVAR_GET(gtav_above_30), std::memory_order_relaxed);
}

void KeepClockFractions(uint8_t* base, const ClockState (&before)[std::size(kClocks)]) {
  static float carried[std::size(kClocks)] = {};
  for (size_t i = 0; i < std::size(kClocks); ++i) {
    const uint32_t clock = kClocks[i], time = Load32(base, clock);
    const float ms = LoadFloat(base, clock + kClockStep) * 1000.0f, whole = std::trunc(ms);
    const bool advanced = Load32(base, clock + kClockFrames) == before[i].frames + 1 && ms > 0.0f && ms < 1000.0f &&
                          time - before[i].time == uint32_t(whole);
    carried[i] = advanced ? carried[i] + (ms - whole) : 0.0f;
    const uint32_t extra = uint32_t(carried[i]);
    carried[i] -= float(extra);
    if (extra) Store32(base, clock, time + extra);
    if (clock == kGameClock) g_script_ms.store(extra, std::memory_order_relaxed);
  }
}

void KeepRadarStep(uint8_t* base) {
  static uint32_t stepped = 0;
  const uint32_t updated = Load32(base, kRadarUpdated);
  if (updated < stepped || updated - stepped > kRadarStepMs) stepped = updated;
  StoreChanged(base, kRadarUpdated, stepped);
}

}  // namespace

namespace gtav {
thread_local bool t_frame_tick = false;
thread_local double t_frame_tick_sleep_ms = 0.0;
}  // namespace gtav

REX_EXTERN(__imp__sub_827B5878);
REX_HOOK_RAW(sub_827B5878) {
  ApplyFrameCap(base);
  gtav::NextFrame();
  gtav::menu::SyncPreferences(base);
  gtav::TickThreadRoles();
  gtav::TickBallast(base);
#if REX_PLATFORM_SWITCH
  gtav::UpdateGyroPause(base);
  blur::SetLsfgPause(blur::kLsfgPauseGameMenu, gtav::menu::PauseMenuOpen(base));
#endif
  gtav::t_frame_tick = true;
  gtav::t_frame_tick_sleep_ms = 0.0;
  __imp__sub_827B5878(ctx, base);
  gtav::t_frame_tick = false;
  if (gtav::t_frame_tick_sleep_ms > 0.0)
    renut::frame_stats::OnGameThreadWait(gtav::t_frame_tick_sleep_ms, 4);
}

REX_EXTERN(__imp__sub_8352BEC8);
REX_HOOK_RAW(sub_8352BEC8) {
  if (!g_above_30.load(std::memory_order_relaxed)) {
    g_script_ms.store(0, std::memory_order_relaxed);
    __imp__sub_8352BEC8(ctx, base);
    return;
  }
  ClockState before[std::size(kClocks)];
  for (size_t i = 0; i < std::size(kClocks); ++i)
    before[i] = {Load32(base, kClocks[i]), Load32(base, kClocks[i] + kClockFrames)};
  __imp__sub_8352BEC8(ctx, base);
  StoreChanged(base, kPhysicsSteps, LoadFloat(base, kFrameTime) < LoadFloat(base, kOneStepBelow) ? 1 : 2);
  KeepClockFractions(base, before);
  KeepRadarStep(base);
}

REX_EXTERN(__imp__sub_835243F0);
REX_HOOK_RAW(sub_835243F0) {
  const uint32_t extra = g_script_ms.load(std::memory_order_relaxed);
  if (extra && (!base[kScriptsPaused] || base[kTimersWhilePaused])) {
    const uint32_t thread = ctx.r3.u32;
    for (const uint32_t timer : {kTimerA, kTimerB}) Store32(base, thread + timer, Load32(base, thread + timer) + extra);
  }
  __imp__sub_835243F0(ctx, base);
}

REX_EXTERN(__imp__sub_831B83A0);
REX_HOOK_RAW(sub_831B83A0) {
  if (g_cap_lifted.load(std::memory_order_relaxed) && ctx.r4.u32 >= kAudioPassesAhead)
    ctx.r4.u64 = ctx.r4.u32 - kAudioPassesAhead;
  __imp__sub_831B83A0(ctx, base);
}
