#pragma once

#include <rex/ppc.h>

#include <cstdint>

namespace gtav {

void ApplyDensity(PPCContext& ctx, uint8_t* base);
void ApplyAmbientTraffic(PPCContext& ctx, uint8_t* base);
void ApplyDrawDistance(PPCContext& ctx, uint8_t* base);
void HoldShadowSun(PPCContext& ctx, uint8_t* base);

}  // namespace gtav
