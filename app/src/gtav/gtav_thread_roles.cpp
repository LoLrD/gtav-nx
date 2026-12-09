#include "gtav_thread_roles.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/xobject.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#if REX_PLATFORM_SWITCH
#include <pthread.h>
#include <threading_switch.h>
#endif

#if defined(SSASR_NO_AB)
#include "renut_engine/gpu/ssasr_no_ab.h"
#else
namespace banjo::renut_gpu {
extern std::atomic<int> g_ab_off;
}  // namespace banjo::renut_gpu
#endif

#if REX_PLATFORM_SWITCH
extern "C" uint64_t RexSwitchPerfCounterRead(unsigned id);
#endif

REXCVAR_DEFINE_BOOL(gtav_thread_roles, true, "GTAV",
                    "Switch priorities by the role the game gives its threads: the main thread "
                    "gtav_thread_main_priority, its render thread (the one running sub_83586920) "
                    "gtav_thread_render_priority, and by the highest priority the game has asked for the others: above "
                    "normal (1-15: its jobs) gtav_thread_job_priority, time critical (16: its audio engine) "
                    "gtav_thread_audio_priority; the rest stay at 0x3B. In-run A/B 270 (main and jobs), 271 (audio), "
                    "273 (render). false: every game thread at 0x3B");
REXCVAR_DEFINE_INT32(gtav_thread_main_priority, 0x39, "GTAV", "Switch priority of the game's main thread")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_job_priority, 0x3A, "GTAV",
                     "Switch priority of the game threads it raises above normal (priority 1 to 15: its jobs)")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_audio_priority, 0x38, "GTAV",
                     "Switch priority of the game threads it asks time critical (priority 16: its audio engine)")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_render_priority, 0x39, "GTAV",
                     "Switch priority of the game's render thread (the one running sub_83586920; the game puts it at "
                     "its main thread's real-time priority at times)")
    .range(0x1C, 0x3B);
REXCVAR_DEFINE_BOOL(gtav_xma_inline, true, "GTAV",
                    "XMA decoded on the kicking thread without waking the XMA Decoder worker (audio_xma_in_worker 3); "
                    "in-run A/B 272. false: audio_xma_in_worker as configured");

REXCVAR_DECLARE(int32_t, audio_xma_in_worker);
REXCVAR_DECLARE(std::string, banjo_renut_ab_targets);

namespace {

constexpr int kBasePriority = 0x3B;
constexpr int kAbChain = 270;
constexpr int kAbAudio = 271;
constexpr int kAbXma = 272;
constexpr int kAbRender = 273;
constexpr int32_t kTimeCritical = 16;
constexpr uint32_t kRenderFunction = 0x83586920;

enum class Role : uint8_t { kOther, kMain, kJob, kAudio, kRender };

const char* RoleName(Role role) {
  switch (role) {
    case Role::kMain: return "main";
    case Role::kJob: return "job";
    case Role::kAudio: return "audio";
    case Role::kRender: return "render";
    default: return "other";
  }
}

struct Entry {
  rex::system::object_ref<rex::system::XThread> thread;
  std::string name;
  uint32_t entry = 0;
  uint32_t function = 0;
  unsigned handle = 0;
  int32_t peak = 0;
  Role role = Role::kOther;
  int applied = kBasePriority;
};

std::mutex g_mutex;
std::vector<Entry> g_threads;
std::atomic<bool> g_added{false};

uint32_t Load32(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return __builtin_bswap32(value);
}

Role RoleOf(bool main_thread, uint32_t function, int32_t peak) {
  if (main_thread) return Role::kMain;
  if (function == kRenderFunction) return Role::kRender;
  if (peak == kTimeCritical) return Role::kAudio;
  if (peak >= 1 && peak < kTimeCritical) return Role::kJob;
  return Role::kOther;
}

int Wanted(Role role, int off) {
  if (!REXCVAR_GET(gtav_thread_roles)) return kBasePriority;
  switch (role) {
    case Role::kMain: return off == kAbChain ? kBasePriority : REXCVAR_GET(gtav_thread_main_priority);
    case Role::kJob: return off == kAbChain ? kBasePriority : REXCVAR_GET(gtav_thread_job_priority);
    case Role::kAudio: return off == kAbAudio ? kBasePriority : REXCVAR_GET(gtav_thread_audio_priority);
    case Role::kRender: return off == kAbRender ? kBasePriority : REXCVAR_GET(gtav_thread_render_priority);
    default: return kBasePriority;
  }
}

bool SetPriority(unsigned handle, int priority) {
#if REX_PLATFORM_SWITCH
  return RexSwitchSetThreadPriorityOf(handle, priority);
#else
  (void)handle;
  (void)priority;
  return true;
#endif
}

void ApplyRoles(int off) {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (Entry& e : g_threads) {
    if (!e.thread->is_running()) continue;
    e.peak = std::max(e.peak, e.thread->priority());
    const Role role = RoleOf(e.thread->main_thread(), e.function, e.peak);
    if (role != e.role) {
      REXLOG_INFO("[thread-roles] {} (start {:08X}, function {:08X}): role {}, the game's highest priority {}", e.name,
                  e.entry, e.function, RoleName(role), e.peak);
      e.role = role;
    }
    const int want = Wanted(role, off);
    if (want == e.applied) continue;
    if (SetPriority(e.handle, want)) e.applied = want;
  }
}

bool InAbList(int target) {
  const std::string list = REXCVAR_GET(banjo_renut_ab_targets) + ",";
  int n = 0;
  bool digit = false;
  for (const char c : list) {
    if (c >= '0' && c <= '9') {
      n = n * 10 + (c - '0');
      digit = true;
      continue;
    }
    if (digit && n == target) return true;
    n = 0;
    digit = false;
  }
  return false;
}

struct Half {
  double seconds = 0;
  uint64_t starved = 0;
  uint64_t mixed = 0;
};

int HalfIndex(int off) {
  switch (off) {
    case kAbChain: return 1;
    case kAbAudio: return 2;
    case kAbXma: return 3;
    case kAbRender: return 4;
    default: return 0;
  }
}

void Report(const std::array<Half, 5>& halves) {
  static const char* const kNames[5] = {"all on", "270 off", "271 off", "272 off", "273 off"};
  std::string line;
  for (size_t i = 0; i < halves.size(); ++i) {
    const Half& h = halves[i];
    if (h.seconds <= 0) continue;
    line += fmt::format("; {} {:.0f} s: {:.2f} requests without data a second, {:.1f} blocks mixed a second", kNames[i],
                        h.seconds, h.starved / h.seconds, h.mixed / h.seconds);
  }
  REXLOG_INFO("[thread-roles A/B] {}", line.empty() ? std::string("no halves yet") : line.substr(2));
}

}  // namespace

extern "C" void RexAppGuestThreadStarting(uint32_t entry, uint32_t context, uint8_t* base, const char* name,
                                          uint32_t game_cpu) {
  rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
  if (!thread || !thread->is_guest_thread()) return;
  Entry e;
  e.thread = rex::system::retain_object(thread);
  e.name = name ? name : "";
  e.entry = entry;
  e.function = context ? Load32(base, context) : 0;
  e.peak = thread->priority();
#if REX_PLATFORM_SWITCH
  e.handle = RexSwitchHandleFor(pthread_self());
#endif
  REXLOG_INFO("[thread-roles] {} starts at {:08X}: context {:08X}, its first words {:08X} {:08X}, processor {}, the "
              "game's priority {}{}",
              e.name, entry, context, e.function, context ? Load32(base, context + 4) : 0, game_cpu, e.peak,
              thread->main_thread() ? ", main thread" : "");
  std::lock_guard<std::mutex> lock(g_mutex);
  g_threads.push_back(std::move(e));
  g_added.store(true, std::memory_order_release);
}

namespace gtav {

void TickThreadRoles() {
  using clock = std::chrono::steady_clock;
  static clock::time_point next_scan{};
  static clock::time_point last = clock::now();
  static clock::time_point next_report = clock::now() + std::chrono::seconds(10);
  static int last_off = -1;
  static const int32_t configured_xma = REXCVAR_GET(audio_xma_in_worker);
  static const bool measured =
      REX_PLATFORM_SWITCH && (InAbList(kAbChain) || InAbList(kAbAudio) || InAbList(kAbXma) || InAbList(kAbRender));
  static std::array<Half, 5> halves{};
#if REX_PLATFORM_SWITCH
  static uint64_t starved_at = RexSwitchPerfCounterRead(25);
  static uint64_t mixed_at = RexSwitchPerfCounterRead(24);
#endif

  const clock::time_point now = clock::now();
  const int off = banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed);

  if (measured) {
    Half& h = halves[HalfIndex(last_off)];
    h.seconds += std::chrono::duration<double>(now - last).count();
#if REX_PLATFORM_SWITCH
    const uint64_t starved = RexSwitchPerfCounterRead(25);
    const uint64_t mixed = RexSwitchPerfCounterRead(24);
    h.starved += starved - starved_at;
    h.mixed += mixed - mixed_at;
    starved_at = starved;
    mixed_at = mixed;
#endif
    if (now >= next_report) {
      next_report = now + std::chrono::seconds(10);
      Report(halves);
    }
  }
  last = now;

  if (REXCVAR_GET(gtav_xma_inline)) {
    const int32_t mode = off == kAbXma ? configured_xma : 3;
    if (REXCVAR_GET(audio_xma_in_worker) != mode) REXCVAR_SET(audio_xma_in_worker, mode);
  }

  if (off == last_off && now < next_scan && !g_added.exchange(false, std::memory_order_acq_rel)) return;
  last_off = off;
  next_scan = now + std::chrono::milliseconds(500);
  ApplyRoles(off);
}

}  // namespace gtav
