#pragma once

#include "gtav_words.h"

#include <rex/ppc.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace gtav::cheats {

inline constexpr Words kOffOnline = {"Cheats are off in GTA Online", "В Online читы выключены", "网络游戏中已关闭作弊"};

bool Run(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line);
void Tick(PPCContext& ctx, uint8_t* base, uint32_t ped, std::chrono::steady_clock::time_point now);
bool Busy();
bool WearReady();
void TickWear(PPCContext& ctx, uint8_t* base, uint32_t ped);
bool OffOnline(PPCContext& ctx, uint8_t* base, const std::string& line);
bool Refused(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line);
bool ToggleOn(std::string_view command);
void SetPlayerInvincible(PPCContext& ctx, uint8_t* base, bool on);
bool BetweenMissions(PPCContext& ctx, uint8_t* base);
uint32_t GlobalAddress(uint32_t index);
void MarkCheat(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::cheats
