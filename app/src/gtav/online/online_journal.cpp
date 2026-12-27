#include "online_journal.h"

#include "online_peer.h"

#include <rex/logging.h>
#include <rex/platform.h>

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <string>

#if REX_PLATFORM_SWITCH
#include <malloc.h>
#include <unistd.h>
extern "C" char* fake_heap_end;
#endif

namespace {

using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;

constexpr auto kEvery = std::chrono::seconds(30);

struct Journal {
  uint32_t frame = 0, frames = 0, players = 0;
  Clock::time_point since{}, last{};
  Milliseconds longest{};
};

Journal g;

std::string Memory() {
#if REX_PLATFORM_SWITCH
  const struct mallinfo heap = mallinfo();
  const size_t room = size_t(fake_heap_end - static_cast<char*>(sbrk(0)));
  return fmt::format("; memory: {} MB in use, {} MB free", size_t(heap.uordblks) >> 20, (size_t(heap.fordblks) + room) >> 20);
#else
  return {};
#endif
}

std::string Line() {
  const gtav::online::Traffic traffic = gtav::online::TakeTraffic();
  if (!traffic.came) return "; no friend on the line";
  return fmt::format("; the friend: {} packets came, {:.1f} % lost, {}", traffic.came,
                     100.0 * double(traffic.lost) / double(traffic.lost + traffic.came),
                     traffic.delay_ms < 0 ? "delay not known" : fmt::format("{} ms there and back", traffic.delay_ms));
}

}  // namespace

namespace gtav::online {

void StartJournal() {
  g = {};
  g.since = g.last = Clock::now();
  REXLOG_INFO("[online] journal: going in{}", Memory());
}

void KeepJournal(uint32_t frame, uint32_t players) {
  if (frame == g.frame) return;
  const auto now = Clock::now();
  if (g.frame) g.longest = std::max(g.longest, Milliseconds(now - g.last));
  g.frame = frame;
  g.last = now;
  ++g.frames;
  if (players == g.players && now - g.since < kEvery) return;
  const double seconds = std::chrono::duration<double>(now - g.since).count();
  REXLOG_INFO("[online] journal: {:.0f} s, {:.1f} frames a second, the longest {:.0f} ms; players {}{}{}", seconds,
              g.frames / std::max(seconds, 0.001), g.longest.count(), players, Line(), Memory());
  g.players = players;
  g.since = now;
  g.frames = 0;
  g.longest = {};
}

void EndJournal() { REXLOG_INFO("[online] journal: out again{}", Memory()); }

}  // namespace gtav::online
