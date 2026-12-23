#include "gtav_sound_lookahead.h"

#include <rex/cvar.h>
#include <rex/ppc.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <cstdint>
#include <cstring>

REXCVAR_DEFINE_BOOL(gtav_audio_exact_starts, true, "GTAV",
                    "Sounds that start by themselves one after another (rotor beats, automatic fire) are handed over up to "
                    "50 ms ahead with their exact time and the volume they start at, so they keep their rhythm however rarely the "
                    "audio controller runs. "
                    "false: the game's 15 ms, enough only for its own period");

namespace {

constexpr uint32_t kGameLookaheadMs = 15;
constexpr uint32_t kPrepareMs = 2 * gtav::kSoundLookaheadMs - kGameLookaheadMs;
constexpr uint32_t kPreparedAtOnce = 4;
constexpr uint32_t kBeatPeriod = 144;

uint32_t LookaheadMs() { return REXCVAR_GET(gtav_audio_exact_starts) ? gtav::kSoundLookaheadMs : kGameLookaheadMs; }

}

void GtavSoundWait(PPCRegister& wait) { wait.u32 -= std::min(wait.u32, LookaheadMs() - kGameLookaheadMs); }

void GtavSoundDeadline(PPCRegister& until) { until.u32 += LookaheadMs() - kGameLookaheadMs; }

void GtavSoundPrepare(PPCRegister& until, PPCRegister& beats) {
  if (!REXCVAR_GET(gtav_audio_exact_starts)) return;
  uint32_t period;
  std::memcpy(&period, rex::system::kernel_memory()->TranslateVirtual<const uint8_t*>(beats.u32 + kBeatPeriod), 4);
  until.u32 += std::clamp(__builtin_bswap32(period) * kPreparedAtOnce, kGameLookaheadMs, kPrepareMs) - kGameLookaheadMs;
}

bool GtavSoundStarts(PPCRegister& wait) { return wait.u32 <= LookaheadMs(); }

void GtavSoundBeforeStart(PPCRegister& elapsed, PPCRegister& start) {
  if (REXCVAR_GET(gtav_audio_exact_starts) && elapsed.s32 < start.s32 && start.u32 - elapsed.u32 <= LookaheadMs())
    elapsed.u32 = start.u32;
}
