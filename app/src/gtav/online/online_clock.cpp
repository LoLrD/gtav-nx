#include "online_clock.h"

#include "../gtav_guest.h"
#include "online_peer.h"

#include <rex/logging.h>

#include <cstdint>
#include <cstdlib>
#include <numeric>

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFrameCount = At(0x1DDDBEC);
constexpr uint32_t kTimeStamps = At(0x0000A38), kTicks = 16;
constexpr uint32_t kAskedAt = At(0x1D7E900), kPosixThen = At(0x1D7E908);
constexpr uint32_t kGameMinute = At(0x1A6D3D8), kWeatherCircle = At(0x1A71BF8), kMinutesADay = 1440;
constexpr int64_t kNoticed = 3000;

struct Shifted {
  uint32_t frame = 0;
  int64_t by = 0;
  uint64_t written = 0;
};

Shifted g;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }
uint64_t Long(uint8_t* base, uint32_t at) { return uint64_t(Word(base, at)) << 32 | Word(base, at + 4); }

void PutLong(uint8_t* base, uint32_t at, uint64_t value) {
  Put(Host(base, at), uint32_t(value >> 32));
  Put(Host(base, at + 4), uint32_t(value));
  Mark(base, at, 8);
}

int64_t ShortestWay(uint64_t from, uint64_t to, uint64_t circle) {
  const uint64_t ahead = (to % circle + circle - from % circle) % circle;
  return ahead > circle / 2 ? int64_t(ahead) - int64_t(circle) : int64_t(ahead);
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
  if (asked != g.written) now += g.by;
  if (const auto host = HostClock()) {
    if (const int64_t way = ShortestWay(now, *host, circle); std::abs(way) > kNoticed) {
      REXLOG_INFO("[online] clock: the host's is {} s ahead; the time of day and the weather go {} s to match it", int64_t(*host - now) / 1000,
                  way / 1000);
      now += way;
      g.by += way;
    }
  }
  if (g.by || g.written) {
    PutLong(base, kPosixThen, now);
    PutLong(base, kAskedAt, ticks);
    g.written = ticks;
  }
  ShareClock(now);
}

void ReleaseClock(uint8_t* base) {
  if (g.written) PutLong(base, kAskedAt, 0);
  g = {};
}

}  // namespace gtav::online
