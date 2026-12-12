#pragma once

#include <cstdint>
#include <cstring>

namespace gtav {

inline constexpr uint32_t kCutsceneManagerPtr = 0x83A6BE68u;
inline constexpr uint32_t kCutscenePlayingFlag = 3412u;
inline constexpr uint32_t kCutsceneLoadedFlag = 3415u;
inline constexpr uint32_t kCutsceneRunningFlag = 3147u;

inline bool CutsceneFlag(const uint8_t* base, uint32_t flag) {
  uint32_t manager;
  std::memcpy(&manager, base + kCutsceneManagerPtr, 4);
  manager = __builtin_bswap32(manager);
  return manager && base[manager + flag] != 0;
}

inline bool CutscenePlaying(const uint8_t* base) { return CutsceneFlag(base, kCutscenePlayingFlag); }

}
