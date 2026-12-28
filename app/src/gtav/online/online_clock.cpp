#include "online_clock.h"

#include "../gtav_guest.h"
#include "net/online_time.h"
#include "online_files.h"
#include "online_peer.h"

#include <rex/logging.h>
#include <rex/runtime.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <numeric>
#include <optional>

namespace {

using namespace gtav::guest;
namespace online_time = gtav::online::online_time;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFrameCount = At(0x1DDDBEC);
constexpr uint32_t kTimeStamps = At(0x0000A38), kTicks = 16;
constexpr uint32_t kAskedAt = At(0x1D7E900), kPosixThen = At(0x1D7E908);
constexpr uint32_t kGameMinute = At(0x1A6D3D8), kWeatherCircle = At(0x1A71BF8), kMinutesADay = 1440;
constexpr auto kKeepEvery = std::chrono::minutes(5);

struct Shifted {
  uint32_t frame = 0;
  std::optional<uint64_t> by;
  uint64_t written = 0;
  online_time::Kept last;
  std::chrono::steady_clock::time_point next_keep{};
};

Shifted g;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }
uint64_t Long(uint8_t* base, uint32_t at) { return uint64_t(Word(base, at)) << 32 | Word(base, at + 4); }

void PutLong(uint8_t* base, uint32_t at, uint64_t value) {
  Put(Host(base, at), uint32_t(value >> 32));
  Put(Host(base, at + 4), uint32_t(value));
  Mark(base, at, 8);
}

std::filesystem::path File() { return rex::Runtime::instance()->user_data_root() / "online" / "clock.bin"; }

online_time::Kept ReadKept() {
  online_time::Kept kept;
  std::array<char, sizeof(kept)> data;
  if (std::ifstream(gtav::online::Latest(File()), std::ios::binary).read(data.data(), data.size())) std::memcpy(&kept, data.data(), data.size());
  return kept;
}

void Keep() {
  std::array<char, sizeof(g.last)> data;
  std::memcpy(data.data(), &g.last, data.size());
  gtav::online::WriteWhole(File(), data);
  g.next_keep = std::chrono::steady_clock::now() + kKeepEvery;
}

uint64_t Agreed(uint64_t now, uint64_t circle) {
  if (const auto host = gtav::online::HostClock()) return online_time::WithHost(now, *host);
  if (const auto latest = gtav::online::LatestClock()) return online_time::WithFriends(now, *latest, circle);
  return now;
}

}  // namespace

namespace gtav::online {

void HoldClock(uint8_t* base) {
  const uint32_t frame = Word(base, kFrameCount);
  if (frame == g.frame) return;
  g.frame = frame;
  const uint64_t asked = Long(base, kAskedAt), ticks = Word(base, Word(base, kTimeStamps) + kTicks) | 1;
  const uint64_t circle = std::lcm(uint64_t(Word(base, kGameMinute)) * kMinutesADay, uint64_t(Word(base, kWeatherCircle)));
  if (!asked || !circle) return;
  uint64_t now = Long(base, kPosixThen) + ticks - asked;
  if (asked != g.written) {
    if (!g.by) g.by = online_time::Continued(ReadKept(), now) - now;
    now += *g.by;
  }
  const uint64_t agreed = Agreed(now, circle);
  if (agreed != now) {
    REXLOG_INFO("[online] clock: goes {} s to match the friends", int64_t(agreed - now) / 1000);
    *g.by += agreed - now;
    g.next_keep = {};
  }
  PutLong(base, kPosixThen, agreed);
  PutLong(base, kAskedAt, ticks);
  g.written = ticks;
  g.last = {agreed - *g.by, agreed};
  ShareClock(agreed);
  if (std::chrono::steady_clock::now() >= g.next_keep) Keep();
}

void ReleaseClock(uint8_t* base) {
  if (!g.written) return;
  Keep();
  PutLong(base, kAskedAt, 0);
  g = {};
}

}  // namespace gtav::online
