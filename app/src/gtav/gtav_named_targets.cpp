#include "gtav_script_call.h"

#include <rex/hook.h>
#include <rex/ppc.h>

#include <cstdint>

REX_EXTERN(sub_835611B8);
REX_EXTERN(sub_83563870);
REX_EXTERN(__imp__sub_82C6B2E0);

namespace {
constexpr uint32_t kTargets = 0x83B1B680;
constexpr uint32_t kTargetSize = 44;
constexpr uint32_t kTargetCount = 352;
constexpr uint32_t kTargetOwner = 4;
constexpr uint32_t kTargetModel = 12;
constexpr uint32_t kTargetReleased = 37;
constexpr uint32_t kNoModel = 0xFFFF;
constexpr uint32_t kModelTargetOwner = 92;
constexpr uint32_t kStackGap = 512;

using gtav::script::Handler;
using gtav::script::Load32;

uint32_t CallGame(PPCContext& ctx, uint8_t* base, Handler function, uint32_t argument) {
  const PPCContext saved = ctx;
  ctx.r1.u32 = (ctx.r1.u32 - kStackGap) & ~15u;
  ctx.r3.u64 = argument;
  ctx.r4.u64 = 0;
  rex::ppc::CallGuest(function, ctx, base);
  const uint32_t result = ctx.r3.u32;
  ctx = saved;
  return result;
}

bool HasUnlinkedTarget(const uint8_t* base, uint32_t owner) {
  const uint32_t count = Load32(base, kTargets + kTargetCount);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t target = kTargets + i * kTargetSize;
    if (Load32(base, target + kTargetOwner) == owner && Load32(base, target + kTargetModel) == kNoModel &&
        !base[target + kTargetReleased])
      return true;
  }
  return false;
}

bool LinksWhenModelLoads(PPCContext& ctx, uint8_t* base, uint32_t model_hash) {
  const uint32_t model = CallGame(ctx, base, sub_835611B8, model_hash);
  return model && !CallGame(ctx, base, sub_83563870, model) &&
         HasUnlinkedTarget(base, Load32(base, model + kModelTargetOwner));
}
}  // namespace

REX_HOOK_RAW(sub_82C6B2E0) {
  const uint32_t model_hash = ctx.r3.u32;
  __imp__sub_82C6B2E0(ctx, base);
  if (!ctx.r3.u8 && LinksWhenModelLoads(ctx, base, model_hash)) ctx.r3.u64 = 1;
}
