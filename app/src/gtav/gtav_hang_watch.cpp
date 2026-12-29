#include "gtav_hang_watch.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/wait_registry.h>
#include <rex/system/xobject.h>
#include <rex/thread/semaphore_word.h>

#include <fmt/format.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

REXCVAR_DEFINE_INT32(gtav_hang_watch_seconds, 0, "GTAV",
                     "Diagnostics: after this many seconds with no draw, write once to the log (\"[hang]\") the guest "
                     "waits blocked now with each semaphore's count, and the main thread's queue of finished requests: "
                     "outstanding count, waiting flag, positions, slots and semaphore (0 = off; turns the wait registry on)")
    .range(0, 600)
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace banjo::renut_gpu {
extern uint64_t g_ab_draws;
}

namespace gtav::hang_watch {
namespace {

constexpr uint32_t kDoneQueue = 0x83E37BB8u;
constexpr uint32_t kOutstanding = 0;
constexpr uint32_t kWaiting = 4;
constexpr uint32_t kPush = 8;
constexpr uint32_t kPop = 12;
constexpr uint32_t kSeqs = 16;
constexpr uint32_t kItems = 2064;
constexpr uint32_t kSemaphore = 4112;
constexpr uint32_t kSlots = 512;

uint32_t Get(uint32_t at) {
  uint32_t v;
  std::memcpy(&v, rex::system::kernel_memory()->TranslateVirtual<const uint8_t*>(at), 4);
  return __builtin_bswap32(v);
}

std::string Semaphore(uint32_t handle) {
  auto* ks = rex::system::kernel_state();
  auto object = ks->object_table()->LookupObject<rex::system::XObject>(handle);
  if (!object) return "no object";
  using Word = rex::thread::SemaphoreWord;
  Word* word = object->fast_semaphore();
  if (!word) return fmt::format("type {}", uint32_t(object->type()));
  const uint64_t threads = uint64_t(word->address()->load(std::memory_order_acquire)) << 32;
  return fmt::format("count {}, slow {}, sleepers {}", word->Count(), (threads & (Word::kRetired - Word::kSlowOne)) >> 32,
                     Word::Blocked(threads));
}

std::string DoneQueue() {
  const uint32_t push = Get(kDoneQueue + kPush), pop = Get(kDoneQueue + kPop);
  const uint32_t handle = Get(kDoneQueue + kSemaphore);
  std::string out = fmt::format(
      "[hang] finished-request queue: outstanding {}, waiting flag {}, push {}, pop {}, queued {}, semaphore {:08X} ({})",
      Get(kDoneQueue + kOutstanding), Get(kDoneQueue + kWaiting), push, pop, push - pop, handle, Semaphore(handle));
  for (uint32_t pos = pop - 2; pos - (pop - 2) < 12 && pos != push + 2; ++pos) {
    const uint32_t slot = pos % kSlots;
    const uint32_t seq = Get(kDoneQueue + kSeqs + slot * 4);
    out += fmt::format(" | {}: seq {} ({}) item {:08X}", pos, seq,
                       seq == pos + 1 ? "ready" : seq == pos ? "free" : "other", Get(kDoneQueue + kItems + slot * 4));
  }
  return out;
}

std::string Waits() {
  namespace wr = rex::system::waitreg;
  static wr::WaitView waits[128];
  const size_t n = wr::CopyWaits(waits, 128);
  std::sort(waits, waits + n, [](const wr::WaitView& a, const wr::WaitView& b) { return a.since_ns < b.since_ns; });
  const uint64_t now = wr::NowNs();
  std::string out = fmt::format("[hang] guest waits blocked now: {}\n", n);
  for (size_t i = 0; i < n; ++i) {
    const wr::WaitView& w = waits[i];
    const wr::SignalView s = wr::FindSignal(w.handle);
    out += fmt::format(
        "[hang]   t{} waits on {:08X} ({}, kind {}, {} objects, timeout {} ms) for {:.1f} s; guest LR {:08X}, callers "
        "{:08X} {:08X} {:08X} {:08X}; {}\n",
        w.host_thread, w.handle, Semaphore(w.handle), w.kind, w.count, w.timeout_ms,
        now > w.since_ns ? double(now - w.since_ns) / 1e9 : 0.0, w.guest[0], w.guest[1], w.guest[2], w.guest[3],
        w.guest[4],
        !s.seen ? std::string("never set or released since the start")
                : fmt::format("set or released {} times, the last {:.1f} s ago by t{} ({} the wait began)", s.sets,
                              now > s.last_set_ns ? double(now - s.last_set_ns) / 1e9 : 0.0, s.last_setter,
                              s.last_set_ns > w.since_ns ? "after" : "before"));
  }
  return out;
}

void Dump(int seconds) {
  REXLOG_WARN("[hang] {} s with no draw", seconds);
  REXLOG_WARN("{}", Waits());
  REXLOG_WARN("{}", DoneQueue());
}

void Watch(int seconds) {
  uint64_t last = 0;
  auto since = std::chrono::steady_clock::now();
  bool dumped = false;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const uint64_t draws = reinterpret_cast<const volatile uint64_t&>(banjo::renut_gpu::g_ab_draws);
    const auto now = std::chrono::steady_clock::now();
    if (draws != last || draws == 0) {
      if (dumped) REXLOG_WARN("[hang] draws again");
      last = draws;
      since = now;
      dumped = false;
      continue;
    }
    if (!dumped && now - since >= std::chrono::seconds(seconds)) {
      dumped = true;
      Dump(seconds);
    }
  }
}

}  // namespace

void Start() {
  const int seconds = REXCVAR_GET(gtav_hang_watch_seconds);
  if (seconds <= 0) return;
  rex::system::waitreg::TurnOn(true, false);
  new std::thread(Watch, seconds);
}

}  // namespace gtav::hang_watch
