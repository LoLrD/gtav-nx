#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>

REXCVAR_DEFINE_BOOL(gtav_hud_ammo_once, false, "GTAV",
                    "While the hero aims, shoots or stands in cover, the game sends the ammo count to the screen every "
                    "frame, changed or not, and the screen sets the same text again. true: the same count is sent again "
                    "only after half a second, a change or another command to the weapon's part of the screen; the game "
                    "hides the count 5 seconds after the last one. Live. false: every frame, as the game");

REX_EXTERN(__imp__sub_82280EC0);

namespace gtav {
namespace {

using Clock = std::chrono::steady_clock;
using script::Load32;

constexpr uint32_t kNumber = 3, kString = 4;
constexpr uint32_t kValueSize = 16, kValueType = 4, kValueData = 8;
constexpr uint32_t kAmmoArguments = 5;
constexpr uint32_t kThreadFlags = 316, kDrawThread = 2;
constexpr uint32_t kAnswerSlot = 92, kNoAnswer = 0xFFFFFFFFu;
constexpr auto kSendAgain = std::chrono::milliseconds(500);

struct Call {
  uint32_t movie = 0;
  std::array<uint64_t, kAmmoArguments - 1> numbers{};
  bool operator==(const Call&) const = default;
};

Call g_sent;
Clock::time_point g_sent_at{};

uint32_t Type(const uint8_t* base, uint32_t value) { return Load32(base, value + kValueType); }

uint64_t Number(const uint8_t* base, uint32_t value) {
  return uint64_t(Load32(base, value + kValueData)) << 32 | Load32(base, value + kValueData + 4);
}

bool Text(const uint8_t* base, uint32_t at, const char* text) {
  return std::strcmp(reinterpret_cast<const char*>(base + at), text) == 0;
}

bool Runs(const PPCContext& ctx, const uint8_t* base) {
  return (ctx.r10.u32 & 0xFF) || (Load32(base, Load32(base, ctx.r13.u32) + kThreadFlags) & kDrawThread);
}

bool ToPart(const PPCContext& ctx, const uint8_t* base) {
  return ctx.r9.u32 >= 2 && Text(base, ctx.r7.u32, "CONTAINER_METHOD") && Type(base, ctx.r8.u32) == kNumber &&
         Type(base, ctx.r8.u32 + kValueSize) == kString;
}

bool AmmoCount(const PPCContext& ctx, const uint8_t* base) {
  if (ctx.r9.u32 != kAmmoArguments || !Text(base, Load32(base, ctx.r8.u32 + kValueSize + kValueData), "SET_AMMO_COUNT"))
    return false;
  for (uint32_t i = 2; i < kAmmoArguments; ++i)
    if (Type(base, ctx.r8.u32 + kValueSize * i) != kNumber) return false;
  return Load32(base, ctx.r1.u32 + kAnswerSlot) == kNoAnswer;
}

bool SameAmmo(const PPCContext& ctx, const uint8_t* base) {
  const bool to_part = ToPart(ctx, base);
  if (!to_part || !AmmoCount(ctx, base)) {
    const bool other_part = to_part && Number(base, ctx.r8.u32) != g_sent.numbers[0];
    if (ctx.r4.u32 == g_sent.movie && !other_part) g_sent_at = {};
    return false;
  }
  Call call{ctx.r4.u32, {Number(base, ctx.r8.u32)}};
  for (uint32_t i = 2; i < kAmmoArguments; ++i) call.numbers[i - 1] = Number(base, ctx.r8.u32 + kValueSize * i);
  const auto now = Clock::now();
  if (call == g_sent && now - g_sent_at < kSendAgain) return true;
  g_sent = call;
  g_sent_at = now;
  return false;
}

}  // namespace
}  // namespace gtav

REX_HOOK_RAW(sub_82280EC0) {
  if (!REXCVAR_GET(gtav_hud_ammo_once) || !gtav::Runs(ctx, base) || !gtav::SameAmmo(ctx, base)) {
    __imp__sub_82280EC0(ctx, base);
    return;
  }
  std::memset(base + ctx.r3.u32, 0, gtav::kValueSize);
}
