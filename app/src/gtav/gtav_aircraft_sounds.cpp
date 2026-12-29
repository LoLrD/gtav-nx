#include "gtav_script_call.h"

#include <rex/hook.h>

#include <cstdint>

namespace {

using gtav::script::Load32;
using gtav::script::Store32;

constexpr uint32_t kDetailedVehicles = 0x838ECD64u;
constexpr uint32_t kGameDetailedVehicles = 8;
constexpr uint32_t kVehicleRange = 0x838ECD5Cu;
constexpr uint32_t kFarthestVehicleRange = 0x838ECD74u;

void WithAircraftRange(PPCContext& ctx, uint8_t* base, gtav::script::Handler detail) {
  if (Load32(base, kDetailedVehicles) >= kGameDetailedVehicles) {
    rex::ppc::CallGuest(detail, ctx, base);
    return;
  }
  const uint32_t range = Load32(base, kVehicleRange);
  Store32(base, kVehicleRange, Load32(base, kFarthestVehicleRange));
  rex::ppc::CallGuest(detail, ctx, base);
  Store32(base, kVehicleRange, range);
}

}

REX_EXTERN(__imp__sub_82382428);
REX_HOOK_RAW(sub_82382428) { WithAircraftRange(ctx, base, __imp__sub_82382428); }

REX_EXTERN(__imp__sub_82383B80);
REX_HOOK_RAW(sub_82383B80) { WithAircraftRange(ctx, base, __imp__sub_82383B80); }
