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
#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_audio_unsync_at_30, false, "GTAV",
                    "Set the game's own no-audio-sync byte (83D0D4CD) each frame: the audio update (sub_831D8A68) "
                    "then stops polling for the audio engine's next 16 ms frame, which held every frame to 32 or "
                    "48 ms and to the audio engine's pace. The game's 30 fps limiter stays.");
REXCVAR_DEFINE_BOOL(gtav_above_30, true, "GTAV",
                    "With frame_cap above 30 or Off and no frame generation: the physics of a frame advance by its own "
                    "time (near 60 fps every other frame advanced twice, cars drove about 50 % faster) and the radar's "
                    "zoom moves. "
                    "false: as the game has them. At 30 fps nothing changes");
REXCVAR_DECLARE(int32_t, gtav_frame_generation);

namespace {

using gtav::script::Load32;
using gtav::script::Store32;

constexpr uint32_t kAudioSyncTimedOut = 0x83D0D4CD;

constexpr uint32_t kPhysicsSteps = 0x8390639C;
constexpr uint32_t kFrameTime = 0x83DDDC2C;
constexpr uint32_t kOneStepBelow = 0x8208EF98;

constexpr uint32_t kRadarUpdated = 0x839FF0D4;
constexpr uint32_t kRadarStepMs = 25;

std::atomic<bool> g_above_30{false};

float LoadFloat(const uint8_t* base, uint32_t at) { return std::bit_cast<float>(Load32(base, at)); }

void StoreChanged(uint8_t* base, uint32_t at, uint32_t value) {
  if (Load32(base, at) != value) Store32(base, at, value);
}

void ApplyFrameCap(uint8_t* base) {
  const bool above = !gtav::settings::CapWithin30() && REXCVAR_GET(gtav_frame_generation) == 0;
  if (REXCVAR_GET(gtav_audio_unsync_at_30)) base[kAudioSyncTimedOut] = 1;
  g_above_30.store(above && REXCVAR_GET(gtav_above_30), std::memory_order_relaxed);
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
    __imp__sub_8352BEC8(ctx, base);
    return;
  }
  __imp__sub_8352BEC8(ctx, base);
  StoreChanged(base, kPhysicsSteps, LoadFloat(base, kFrameTime) < LoadFloat(base, kOneStepBelow) ? 1 : 2);
  KeepRadarStep(base);
}
