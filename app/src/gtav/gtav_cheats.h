#pragma once

#include <rex/ppc.h>

#include <chrono>
#include <cstdint>
#include <string>

namespace gtav::cheats {

bool Run(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line);
void Tick(PPCContext& ctx, uint8_t* base, uint32_t ped, std::chrono::steady_clock::time_point now);
bool Busy();

}  // namespace gtav::cheats
