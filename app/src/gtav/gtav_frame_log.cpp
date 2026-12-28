#include "gtav_frame_log.h"

#include "gtav_guest.h"
#include "renut_engine/perf/frame_stats.h"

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
#include <vector>

#if REX_PLATFORM_SWITCH
#include <threading_switch.h>
#endif

REXCVAR_DEFINE_INT32(gtav_ballast_ms, 0, "GTAV",
                     "Diagnostics: a thread of ours burns this many ms of processor time in every frame, without memory, to "
                     "measure what a ms of another thread costs the frame; 0 = no such work")
    .range(0, 20);
REXCVAR_DEFINE_INT32(gtav_ballast_mb, 0, "GTAV",
                     "Diagnostics: within gtav_ballast_ms's time the thread also reads this many MB of memory the caches do "
                     "not hold, spread evenly over its work, to measure what a MB of another thread costs the frame")
    .range(0, 64);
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
struct Work {
  uint32_t ms = 0, mb = 0;
  explicit operator bool() const { return ms || mb; }
};
Work g_due;
std::atomic<int32_t> g_priority{0};
std::atomic<const uint8_t*> g_base{nullptr};
std::atomic<uint64_t> g_frames{0}, g_late{0}, g_done{0}, g_over{0}, g_read_ns{0};

constexpr size_t kLine = 64;
constexpr size_t kPoolBytes = 8u << 20;
constexpr uint32_t kSlices = 128;

int64_t ThreadNs() {
#if REX_PLATFORM_SWITCH
  return RexSwitchCurrentThreadNs();
#else
  return int64_t(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID));
#endif
}

void BurnUntil(int64_t end) {
  static uint32_t x = 1;
  while (ThreadNs() < end) {
    for (int i = 0; i < 2000; ++i) x = x * 1664525u + 1013904223u;
    std::atomic_signal_fence(std::memory_order_seq_cst);
    volatile uint32_t keep = x;
    (void)keep;
  }
}

int64_t ReadPast(size_t bytes) {
  static const std::vector<uint8_t> pool(kPoolBytes, 1);
  static size_t at = 0;
  const int64_t start = ThreadNs();
  for (size_t left = bytes; left; left -= kLine) {
    (void)*reinterpret_cast<const volatile uint64_t*>(pool.data() + at);
    at = at + kLine < kPoolBytes ? at + kLine : 0;
  }
  return ThreadNs() - start;
}

void Do(const Work& work) {
  const size_t slice = (size_t(work.mb) << 20) / kSlices;
  if (slice) ReadPast(kLine);
  const int64_t start = ThreadNs(), whole = int64_t(work.ms) * 1000000;
  int64_t read = 0;
  for (uint32_t i = 1; i <= kSlices; ++i) {
    if (slice) read += ReadPast(slice);
    BurnUntil(start + whole * i / kSlices);
  }
  g_done.fetch_add(1, std::memory_order_relaxed);
  g_read_ns.fetch_add(uint64_t(read), std::memory_order_relaxed);
  if (ThreadNs() - start > whole + whole / 20) g_over.fetch_add(1, std::memory_order_relaxed);
}

void Run() {
  int32_t applied = 0;
#if REX_PLATFORM_SWITCH
  RexSwitchSetCurrentThreadAnyCore(RexSwitchProcessCoreMask());
#endif
  for (;;) {
    Work work;
    {
      std::unique_lock lock(g_mutex);
      g_wake.wait(lock, [] { return bool(g_due); });
      work = g_due;
    }
    const int32_t priority = g_priority.load(std::memory_order_relaxed);
    if (priority != applied) {
#if REX_PLATFORM_SWITCH
      RexSwitchSetCurrentThreadPriority(priority);
#endif
      applied = priority;
    }
    Do(work);
    std::lock_guard lock(g_mutex);
    g_due = {};
  }
}

}  // namespace

void TickBallast(const uint8_t* base) {
  g_base.store(base, std::memory_order_relaxed);
  using clock = std::chrono::steady_clock;
  static clock::time_point report = clock::now();
  static bool started = false;
  static Work last;
  const Work work{uint32_t(REXCVAR_GET(gtav_ballast_ms)), uint32_t(REXCVAR_GET(gtav_ballast_mb))};
  if (work) {
    last = work;
    g_priority.store(REXCVAR_GET(gtav_ballast_priority), std::memory_order_relaxed);
    if (!started) {
      started = true;
      new std::thread(Run);
    }
    bool late = false;
    {
      std::lock_guard lock(g_mutex);
      late = bool(g_due);
      if (!late) g_due = work;
    }
    g_frames.fetch_add(1, std::memory_order_relaxed);
    if (late) g_late.fetch_add(1, std::memory_order_relaxed);
    else g_wake.notify_one();
  }
  const clock::time_point now = clock::now();
  if (now - report < std::chrono::seconds(10)) return;
  report = now;
  const uint64_t frames = g_frames.exchange(0, std::memory_order_relaxed), done = g_done.exchange(0, std::memory_order_relaxed);
  const uint64_t late = g_late.exchange(0, std::memory_order_relaxed), over = g_over.exchange(0, std::memory_order_relaxed);
  const double read_ms = double(g_read_ns.exchange(0, std::memory_order_relaxed)) / 1e6;
  if (frames)
    REXLOG_INFO("[ballast] {} frames with {} ms and {} MB at priority {:#x}: {} done, reading took {:.2f} ms of each, {} went over "
                "the ms asked, {} frames came while the last one's work still ran",
                frames, last.ms, last.mb, g_priority.load(std::memory_order_relaxed), done, done ? read_ms / double(done) : 0.0, over,
                late);
}

uint32_t ActiveBodies() {
  const uint8_t* base = g_base.load(std::memory_order_relaxed);
  const uint32_t level = base ? guest::Get(base + kPhysicsLevel) : 0;
  return level ? guest::Get16(base + level + kActiveBodies) : 0;
}

}  // namespace gtav

extern "C" void RexAppFrameCounters(uint32_t out[5]) {
  static uint64_t slots_before = 0, contexts_before = 0, ns_before = 0;
  static double gpu_before = 0.0;
  const double gpu = renut::frame_stats::GpuSoFar().ms;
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
  out[4] = uint32_t((gpu - gpu_before) * 1000.0);
  gpu_before = gpu;
}
