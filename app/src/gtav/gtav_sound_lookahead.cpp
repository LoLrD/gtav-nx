#include "gtav_guest.h"
#include "gtav_script_call.h"
#include "gtav_sound_lookahead.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/ppc.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <cstdint>
#include <utility>

REXCVAR_DECLARE(int32_t, gtav_audio_controller_ms);

REXCVAR_DEFINE_BOOL(gtav_audio_exact_starts, true, "GTAV",
                    "Sounds that start by themselves one after another (rotor beats, automatic fire) are handed over up to "
                    "66 ms ahead with their exact time and the volume they start at, so they keep their rhythm however "
                    "rarely or late the audio controller runs. false: the game's 15 ms, enough only for its own period");

namespace {

using gtav::script::Load32;
using gtav::script::Store32;

constexpr uint32_t kGameLookaheadMs = 15;
constexpr uint32_t kPrepareMs = 2 * gtav::kSoundLookaheadMs - kGameLookaheadMs;
constexpr uint32_t kPreparedAtOnce = 4;
constexpr uint32_t kHeardLateMs = 2;
constexpr uint32_t kPassMarginMs = 12;

constexpr uint32_t kSoundPools = 0x83D10D3C, kSoundSize = 0x83D10D14, kKillByClass = 0x8398D450;
constexpr uint32_t kPoolSize = 12064, kPoolSounds = 12052;
constexpr uint32_t kAskedAt = 56, kPool = 70, kChildren = 92, kStopping = 109, kState = 112;
constexpr uint32_t kLastBeat = 140, kBeatPeriod = 144, kBeatsLeft = 148, kStarts = 172, kPrepared = 204,
                   kNextChild = 205, kBeatFlags = 206;
constexpr uint32_t kSlots = 8, kNoChild = 0xFF, kEndless = 0xFFFFFFFF;
constexpr uint8_t kStopNow = 8, kStopAsked = 16, kFinishesByItself = 64, kEndSoundSet = 32;
constexpr uint8_t kStateMask = 3, kPlaying = 2, kDead = 3;

gtav::SoundStarts g_starts{};

uint32_t LookaheadMs() { return REXCVAR_GET(gtav_audio_exact_starts) ? gtav::kSoundLookaheadMs : kGameLookaheadMs; }

uint32_t BeatDelayMs() {
  const uint32_t step = uint32_t(REXCVAR_GET(gtav_audio_controller_ms));
  return REXCVAR_GET(gtav_audio_exact_starts) && step ? step + kPassMarginMs : kGameLookaheadMs;
}

uint32_t Child(const uint8_t* base, uint32_t sound, uint32_t slot) {
  const uint32_t pool = Load32(base, kSoundPools) + kPoolSize * base[sound + kPool];
  return Load32(base, pool + kPoolSounds) + Load32(base, kSoundSize) * base[sound + kChildren + slot];
}

bool StopsBeats(const uint8_t* base, uint32_t sound) {
  const uint8_t stopping = base[sound + kStopping], flags = base[sound + kBeatFlags];
  return stopping & kStopNow || (stopping & kStopAsked && flags & kFinishesByItself && !(flags & kEndSoundSet));
}

}

REX_EXTERN(sub_831EB5E8);

namespace {

void DropChild(PPCContext& ctx, uint8_t* base, uint32_t sound, uint32_t slot) {
  const uint32_t child = Child(base, sound, slot);
  const uint8_t state = base[child + kState];
  if ((state & kStateMask) == kPlaying) {
    ctx.r3.u64 = child;
    gtav::guest::CallGuest(ctx, base, Load32(base, kKillByClass + (state & ~kStateMask) - 4));
    base[child + kState] |= kDead;
  }
  ctx.r3.u64 = sound;
  ctx.r4.u64 = slot;
  sub_831EB5E8(ctx, base);
  base[sound + kPrepared] &= uint8_t(~(1u << slot));
}

void TakeBackBeats(PPCContext& ctx, uint8_t* base, uint32_t sound, uint32_t now) {
  const uint32_t asked = Load32(base, sound + kAskedAt);
  const uint32_t given = (int32_t(asked) < 0 ? 0 : now - asked) + BeatDelayMs();
  uint32_t earliest = kSlots, count = 0;
  const PPCContext saved = ctx;
  for (uint32_t slot = 0; slot < kSlots; ++slot) {
    if (base[sound + kChildren + slot] == kNoChild || Load32(base, sound + kStarts + 4 * slot) <= given) continue;
    if (earliest == kSlots || Load32(base, sound + kStarts + 4 * slot) < Load32(base, sound + kStarts + 4 * earliest))
      earliest = slot;
    DropChild(ctx, base, sound, slot);
    ++count;
  }
  ctx = saved;
  if (!count) return;
  g_starts.taken_back += count;
  Store32(base, sound + kLastBeat,
          Load32(base, sound + kStarts + 4 * earliest) - BeatDelayMs() - Load32(base, sound + kBeatPeriod));
  base[sound + kNextChild] = uint8_t(earliest);
  const uint32_t left = Load32(base, sound + kBeatsLeft);
  if (left != kEndless) Store32(base, sound + kBeatsLeft, left + count);
}

}

gtav::SoundStarts gtav::TakeSoundStarts() { return std::exchange(g_starts, {}); }

void GtavSoundWait(PPCRegister& wait) { wait.u32 -= std::min(wait.u32, LookaheadMs() - kGameLookaheadMs); }

void GtavSoundDeadline(PPCRegister& until) { until.u32 += LookaheadMs() - kGameLookaheadMs; }

void GtavSoundPrepare(PPCRegister& until, PPCRegister& sound) {
  if (!REXCVAR_GET(gtav_audio_exact_starts)) return;
  const uint32_t period = Load32(rex::system::kernel_memory()->virtual_membase(), sound.u32 + kBeatPeriod);
  until.u32 += std::clamp(period * kPreparedAtOnce, kGameLookaheadMs, kPrepareMs) - kGameLookaheadMs;
}

void GtavSoundBeat(PPCRegister& start) { start.u32 += BeatDelayMs() - kGameLookaheadMs; }

bool GtavSoundStarts(PPCRegister& wait) {
  const bool starts = wait.u32 <= LookaheadMs();
  g_starts.beats += starts;
  return starts;
}

void GtavSoundLate(PPCRegister& elapsed, PPCRegister& start) {
  const uint32_t late = elapsed.u32 - start.u32;
  ++g_starts.beats;
  g_starts.late += late > kHeardLateMs;
  g_starts.worst_ms = std::max(g_starts.worst_ms, late);
}

void GtavSoundBeforeStart(PPCRegister& elapsed, PPCRegister& start) {
  if (REXCVAR_GET(gtav_audio_exact_starts) && elapsed.s32 < start.s32 && start.u32 - elapsed.u32 <= LookaheadMs())
    elapsed.u32 = start.u32;
}

REX_EXTERN(__imp__sub_8320BB68);
REX_HOOK_RAW(sub_8320BB68) {
  if (REXCVAR_GET(gtav_audio_exact_starts) && StopsBeats(base, ctx.r3.u32))
    TakeBackBeats(ctx, base, ctx.r3.u32, ctx.r4.u32);
  __imp__sub_8320BB68(ctx, base);
}
