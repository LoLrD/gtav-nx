#pragma once

#include <rex/ppc.h>

#include <cstdint>

namespace gtav::online {

void InstallStats();
bool SaveServerStats(PPCContext& ctx, uint8_t* base);
void LoadServerStats(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::online
