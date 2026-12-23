#include "gtav_script_call.h"

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>

#include <cstdint>

REX_EXTERN(sub_8312FDA8);
REX_EXTERN(__imp__sub_8312A1D8);

namespace {
constexpr uint32_t kGameMixer = 0x83D04410;
constexpr uint32_t kMovieSoundSystem = 0x83E56014;
constexpr uint32_t kMixerSoundSystem = 0x83128738;
constexpr uint32_t kOpenMovieTracks = 0x83E5601C;
constexpr uint32_t kIntroMovie = 0x839F64A4;
constexpr uint32_t kStackGap = 512;

using gtav::script::Load32;
using gtav::script::Store32;

void RouteMoviesThroughMixer(PPCContext& ctx, uint8_t* base) {
  if (ctx.r3.u32 == Load32(base, kIntroMovie) || !Load32(base, kGameMixer) ||
      Load32(base, kMovieSoundSystem) == kMixerSoundSystem)
    return;
  const PPCContext saved = ctx;
  const uint32_t tracks = Load32(base, kOpenMovieTracks);
  Store32(base, kOpenMovieTracks, 0);
  ctx.r1.u32 = (ctx.r1.u32 - kStackGap) & ~15u;
  sub_8312FDA8(ctx, base);
  Store32(base, kOpenMovieTracks, tracks);
  ctx = saved;
  REXLOG_INFO("[movie-audio] movies play through the game's mixer now, {} tracks still open outside it", tracks);
}
}  // namespace

REX_HOOK_RAW(sub_8312A1D8) {
  RouteMoviesThroughMixer(ctx, base);
  __imp__sub_8312A1D8(ctx, base);
}
