#pragma once

#include <rex/ppc.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace gtav::mods {

enum class Status { kRunning, kOff, kStopped, kCrashed, kBlocked, kFinished };

struct ModInfo {
  std::string id, title, version, author, description, error, shortcut;
  Status status = Status::kStopped;
  bool has_menu = false;
  double frame_ms = 0.0;
};

enum class Request { kReload, kTurnOn, kTurnOff, kOpenMenu, kShortcut };

inline std::atomic<bool> g_present{false};

void Configure();
bool Due(const uint8_t* base);
void Run(PPCContext& ctx, uint8_t* base);
std::vector<ModInfo> List();
void Ask(Request request, std::string id = {}, std::string value = {});
const std::vector<std::string>& Shortcuts();

}  // namespace gtav::mods
