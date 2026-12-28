#pragma once

#include "gtav_words.h"

#include <rex/ppc.h>

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <string_view>

namespace gtav::cheats {

enum class Refusal { kNone, kNotNow, kMission, kPhone };

struct State {
  std::chrono::steady_clock::time_point at{};
  int stars = 0, hour = 0, minute = 0, hero = -1;
  bool marker = false, in_vehicle = false, achievements_off = false, paused = false;
  uint32_t codes = 0;
  std::string weather, character;
  std::map<std::string, Refusal, std::less<>> refusals;
};

inline constexpr Words kOffOnline = {"Cheats are off in GTA Online", "В Online читы выключены", "网络游戏中已关闭作弊"};

bool Run(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line);
void Tick(PPCContext& ctx, uint8_t* base, uint32_t ped, std::chrono::steady_clock::time_point now);
bool Busy();
bool WearReady();
void TickWear(PPCContext& ctx, uint8_t* base, uint32_t ped);
bool OffOnline(PPCContext& ctx, uint8_t* base, const std::string& line);
bool Refused(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line);
bool Waits(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line,
           std::chrono::steady_clock::time_point now);
bool ToggleOn(std::string_view command);
bool CodeOn(const State& state, std::string_view code);
int ThingsOn(const State& state);
State Now();
void SetPlayerInvincible(PPCContext& ctx, uint8_t* base, bool on);
bool BetweenMissions(PPCContext& ctx, uint8_t* base);
uint32_t GlobalAddress(uint32_t index);
void MarkCheat(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::cheats
