#include "gtav_cutscene.h"
#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>

REXCVAR_DEFINE_INT32(gtav_near_shadow_steady, 8, "GTAV",
                     "The sun shadow's nearest map keeps its size while the player fits in it, and is made this many percent "
                     "larger than needed when it has to grow. The game fits it to the player anew every frame, so with the "
                     "camera moving its texels grew and shrank and the edge of a shadow ran along walls in jumps. It shrinks "
                     "only when much less was enough for a while. Nothing changes in a cutscene and on a camera cut. 0: as in "
                     "the game")
    .range(0, 50);

REX_EXTERN(__imp__sub_82707878);

namespace gtav {
namespace {

using script::Load32;
using script::Store32;

constexpr uint32_t kCascadeOnStack = 164, kRadius = 12;
constexpr uint32_t kCameraFlags = 0x838E31B4u, kCameraCut = 0xC0u << 16;
constexpr std::chrono::milliseconds kShrinkAfter{400};
constexpr float kStillFits = 0.6f;

float LoadFloat(const uint8_t* base, uint32_t at) { return std::bit_cast<float>(Load32(base, at)); }

float SteadyRadius(const uint8_t* base, float wanted) {
  using Clock = std::chrono::steady_clock;
  static float held = 0.0f, largest = 0.0f;
  static Clock::time_point fitted{};
  const float spare = float(REXCVAR_GET(gtav_near_shadow_steady)) / 100.0f;
  if (spare <= 0.0f || CutscenePlaying(base) || (Load32(base, kCameraFlags) & kCameraCut)) {
    held = 0.0f;
    return wanted;
  }
  const auto now = Clock::now();
  if (wanted > held) held = wanted * (1.0f + spare);
  if (wanted >= held * kStillFits) {
    fitted = now;
    largest = 0.0f;
    return held;
  }
  largest = std::max(largest, wanted);
  if (now - fitted > kShrinkAfter) {
    held = largest * (1.0f + spare);
    fitted = now;
    largest = 0.0f;
  }
  return held;
}

}  // namespace
}  // namespace gtav

REX_HOOK_RAW(sub_82707878) {
  const uint32_t cascade = gtav::Load32(base, ctx.r1.u32 + gtav::kCascadeOnStack);
  const uint32_t sphere = ctx.r4.u32, low = ctx.r5.u32, high = ctx.r6.u32;
  __imp__sub_82707878(ctx, base);
  if (cascade != 0) return;
  const float wanted = gtav::LoadFloat(base, sphere + gtav::kRadius), radius = gtav::SteadyRadius(base, wanted);
  if (radius == wanted) return;
  gtav::Store32(base, sphere + gtav::kRadius, gtav::script::F(radius));
  for (uint32_t i = 0; i < 12; i += 4) {
    const float center = gtav::LoadFloat(base, sphere + i);
    gtav::Store32(base, low + i, gtav::script::F(center - radius));
    gtav::Store32(base, high + i, gtav::script::F(center + radius));
  }
}
