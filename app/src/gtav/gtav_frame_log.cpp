#include "gtav_frame_log.h"

#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>

#if REX_PLATFORM_SWITCH
#include <threading_switch.h>
#endif

REXCVAR_DEFINE_INT32(gtav_ballast_ms, 0, "GTAV",
                     "Diagnostics: a thread of ours burns this many ms of processor time in every frame, without memory, to "
                     "measure what a ms of another thread costs the frame; 0 = no such work")
    .range(0, 20);
REXCVAR_DEFINE_INT32(gtav_ballast_priority, 0x39, "GTAV",
                     "Diagnostics: the Switch priority of gtav_ballast_ms's thread (0x39: the game's main thread and audio "
                     "engine, 0x3B: its background threads)")
    .range(0x2C, 0x3B);

namespace rex::audio {
void ReadXmaKicks(uint64_t& contexts, uint64_t& ns);
}

namespace gtav {

std::atomic<uint64_t> g_sound_slots{0};

namespace {

constexpr uint32_t kPhysicsLevel = 0x83DDu << 16 | 0x743Cu;
constexpr uint32_t kActiveBodies = 16;

std::mutex g_mutex;
std::condition_variable g_wake;
uint32_t g_due_ms = 0;
std::atomic<int32_t> g_priority{0};
std::atomic<const uint8_t*> g_base{nullptr};
std::atomic<uint64_t> g_frames{0}, g_late{0};

int64_t ThreadNs() {
#if REX_PLATFORM_SWITCH
  return RexSwitchCurrentThreadNs();
#else
  return int64_t(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID));
#endif
}

void Burn(uint32_t ms) {
  const int64_t end = ThreadNs() + int64_t(ms) * 1000000;
  uint32_t x = 1;
  do {
    for (int i = 0; i < 20000; ++i) x = x * 1664525u + 1013904223u;
    std::atomic_signal_fence(std::memory_order_seq_cst);
    volatile uint32_t keep = x;
    (void)keep;
  } while (ThreadNs() < end);
}

void Run() {
  int32_t applied = 0;
#if REX_PLATFORM_SWITCH
  RexSwitchSetCurrentThreadAnyCore(RexSwitchProcessCoreMask());
#endif
  for (;;) {
    uint32_t ms = 0;
    {
      std::unique_lock lock(g_mutex);
      g_wake.wait(lock, [] { return g_due_ms != 0; });
      ms = g_due_ms;
    }
    const int32_t priority = g_priority.load(std::memory_order_relaxed);
    if (priority != applied) {
#if REX_PLATFORM_SWITCH
      RexSwitchSetCurrentThreadPriority(priority);
#endif
      applied = priority;
    }
    Burn(ms);
    std::lock_guard lock(g_mutex);
    g_due_ms = 0;
  }
}

}  // namespace

void TickBallast(const uint8_t* base) {
  g_base.store(base, std::memory_order_relaxed);
  using clock = std::chrono::steady_clock;
  static clock::time_point report = clock::now();
  static bool started = false;
  const int32_t ms = REXCVAR_GET(gtav_ballast_ms);
  if (ms > 0) {
    g_priority.store(REXCVAR_GET(gtav_ballast_priority), std::memory_order_relaxed);
    if (!started) {
      started = true;
      std::thread(Run).detach();
    }
    bool late = false;
    {
      std::lock_guard lock(g_mutex);
      late = g_due_ms != 0;
      if (!late) g_due_ms = uint32_t(ms);
    }
    g_frames.fetch_add(1, std::memory_order_relaxed);
    if (late) g_late.fetch_add(1, std::memory_order_relaxed);
    else g_wake.notify_one();
  }
  const clock::time_point now = clock::now();
  if (now - report < std::chrono::seconds(10)) return;
  report = now;
  if (const uint64_t frames = g_frames.exchange(0, std::memory_order_relaxed))
    REXLOG_INFO("[ballast] {} frames with {} ms at priority {:#x}, {} of them while the last one's work still ran", frames, ms,
                g_priority.load(std::memory_order_relaxed), g_late.exchange(0, std::memory_order_relaxed));
}

uint32_t ActiveBodies() {
  const uint8_t* base = g_base.load(std::memory_order_relaxed);
  const uint32_t level = base ? guest::Get(base + kPhysicsLevel) : 0;
  return level ? guest::Get16(base + level + kActiveBodies) : 0;
}

}  // namespace gtav

extern "C" void RexAppFrameCounters(uint32_t out[4]) {
  static uint64_t slots_before = 0, contexts_before = 0, ns_before = 0;
  const uint64_t slots = gtav::g_sound_slots.load(std::memory_order_relaxed);
  uint64_t contexts = 0, ns = 0;
  rex::audio::ReadXmaKicks(contexts, ns);
  out[0] = uint32_t(slots - slots_before);
  out[1] = uint32_t(contexts >= contexts_before ? contexts - contexts_before : contexts);
  out[2] = uint32_t((ns >= ns_before ? ns - ns_before : ns) / 1000);
  slots_before = slots;
  contexts_before = contexts;
  ns_before = ns;
  out[3] = gtav::ActiveBodies();
}
