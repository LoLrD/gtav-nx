#pragma once

#include <rex/ppc.h>

#include <cstdint>
#include <string>

namespace gtav::ifruit {

std::string OwnPlate();
void AskPlate(PPCContext& ctx, uint8_t* base);
void TickKeyboard(PPCContext& ctx, uint8_t* base);
void Tick(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::ifruit
