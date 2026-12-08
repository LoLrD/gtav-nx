#pragma once

#include <rex/ppc.h>

#include <cstdint>

namespace gtav {

void UpdateGyroAim(PPCContext& ctx, uint8_t* base);
void UpdateGyroPause(const uint8_t* base);

}  // namespace gtav
