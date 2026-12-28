#pragma once

#include <rex/ppc.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace gtav::mods {

enum class Status { kRunning, kOff, kStopped, kCrashed, kBlocked, kFinished };

enum class Delay { kNone, kPause, kLoading };

struct ModInfo {
  std::string id, title, description, error, shortcut;
  Status status = Status::kStopped;
  Delay delay = Delay::kNone;
  bool has_menu = false, newer = false;
};

enum class Request { kReload, kTurnOn, kTurnOff, kRestart, kOpenMenu, kShortcut };

inline constexpr const char* kNoShortcut = "Off";

inline std::atomic<bool> g_present{false};

void Configure();
bool Due(const uint8_t* base);
void Run(PPCContext& ctx, uint8_t* base);
std::vector<ModInfo> List();
std::string Titles();
Delay ReloadDelay();
bool Paused();
void Ask(Request request, std::string id = {}, std::string value = {});

}  // namespace gtav::mods
