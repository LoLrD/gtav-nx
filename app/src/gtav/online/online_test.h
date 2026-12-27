#pragma once

#include <rex/ppc.h>

#include <cstdint>

namespace gtav::online {

void InstallTest();
void TakePress(uint8_t* base);
void TakeCar(PPCContext& ctx, uint8_t* base);
void TakePartner(PPCContext& ctx, uint8_t* base);
void LeaveCode();

}  // namespace gtav::online
