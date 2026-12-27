#pragma once

#include <rex/ppc.h>

#include <cstdint>
#include <string>

namespace gtav::ifruit {

std::string OwnPlate();
void AskPlate();
void Tick(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::ifruit
