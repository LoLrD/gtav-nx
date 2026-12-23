#include "game_menu.h"
#include "gtav_frame_log.h"
#include "gtav_gyro.h"
#include "gtav_thread_roles.h"
#include "gtav_work_budgets.h"
#include "menu/game_menu.h"
#include "renut_engine/perf/frame_stats.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/platform.h>
#include <rex/ppc.h>

#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_audio_unsync_at_30, false, "GTAV",
                    "Set the game's own no-audio-sync byte (83D0D4CD) each frame: the audio update (sub_831D8A68) "
                    "then stops polling for the audio engine's next 16 ms frame, which held every frame to 32 or "
                    "48 ms and to the audio engine's pace. The game's 30 fps limiter stays");

namespace {
constexpr uint32_t kAudioSyncTimedOut = 0x83D0D4CD;
}  // namespace

namespace gtav {
thread_local bool t_frame_tick = false;
thread_local double t_frame_tick_sleep_ms = 0.0;
}  // namespace gtav

REX_EXTERN(__imp__sub_827B5878);
REX_HOOK_RAW(sub_827B5878) {
  if (REXCVAR_GET(gtav_audio_unsync_at_30)) base[kAudioSyncTimedOut] = 1;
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
