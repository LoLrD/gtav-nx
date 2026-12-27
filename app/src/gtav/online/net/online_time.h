#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

namespace gtav::online::online_time {

constexpr uint64_t kHour = 3'600'000, kLatest = 2'051'222'400'000;
constexpr uint64_t kNoticed = 3'000, kStepsBack = 12 * kHour, kLongestAway = 30 * 24 * kHour;

struct Kept {
  uint64_t console = 0, online = 0;
};

inline uint64_t Continued(const Kept& kept, uint64_t console) {
  if (kept.online > kLatest) return console;
  const bool believed = console >= kept.console && console - kept.console < kLongestAway;
  return std::max(console, kept.online + (believed ? console - kept.console : 0));
}

inline uint64_t WithHost(uint64_t now, uint64_t host) {
  if (host > kLatest || now > host + kStepsBack || (now > host ? now - host : host - now) < kNoticed) return now;
  return host;
}

inline uint64_t WithFriends(uint64_t now, uint64_t latest, uint64_t circle) {
  if (latest > kLatest || latest <= now + kStepsBack) return now;
  return now + (latest - now + circle - 1) / circle * circle;
}

}  // namespace gtav::online::online_time
