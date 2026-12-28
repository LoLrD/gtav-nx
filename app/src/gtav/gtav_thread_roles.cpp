#include "gtav_thread_roles.h"
#include "gtav_worker_pool.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/xobject.h>
#include <rex/system/xthread.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#if REX_PLATFORM_SWITCH
#include <pthread.h>
#include <threading_switch.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_thread_roles, true, "GTAV",
                    "Switch priorities by the role the game gives its threads: the main thread "
                    "gtav_thread_main_priority, its render thread (the one running sub_83586920) "
                    "gtav_thread_render_priority, and by the highest priority the game has asked for the others: above "
                    "normal (1-15: its jobs) gtav_thread_job_priority, time critical (16: its audio engine) "
                    "gtav_thread_audio_priority; the rest stay at 0x3B. false: every game thread at 0x3B");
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
REXCVAR_DEFINE_BOOL(gtav_thread_waited_raise, false, "GTAV",
                    "The game threads that run the jobs its main thread polls for (scene jobs sub_835A20E0, scene "
                    "traversal jobs sub_835A0950 and the traversal results they publish, sub_83587E50) get "
                    "gtav_thread_main_priority instead of their role's, from the first such job on")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
REXCVAR_DEFINE_INT32(gtav_thread_waited_priority, 0, "GTAV",
                     "Switch priority of the threads gtav_thread_waited_raise raises; 0 = gtav_thread_main_priority")
    .range(0, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_audio_yields, 0, "GTAV",
                     "Switch priority of the game's audio engine while enough of its sound is ready ahead; with less than that it "
                     "goes before the main thread until it has caught up; 0 = always gtav_thread_audio_priority")
    .range(0, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_particles_priority, 0, "GTAV",
                     "Switch priority of the thread that updates the particles, which the main thread waits for, and of its own "
                     "workers; 0 = as the game's other jobs")
    .range(0, 0x3B);
REXCVAR_DEFINE_INT32(gtav_thread_main_cores, 0, "GTAV",
                     "Switch cores of the game's main thread, one bit a core (5: cores 0 and 2), each thread sets its own at "
                     "its next wait; 0 = every core of the process")
    .range(0, 15);
REXCVAR_DEFINE_INT32(gtav_thread_job_cores, 0, "GTAV", "Switch cores of the game's job threads, as gtav_thread_main_cores")
    .range(0, 15);
REXCVAR_DEFINE_INT32(gtav_thread_audio_cores, 0, "GTAV",
                     "Switch cores of the game's audio engine thread, as gtav_thread_main_cores")
    .range(0, 15);
REXCVAR_DEFINE_INT32(gtav_thread_render_cores, 0, "GTAV",
                     "Switch cores of the game's render thread, as gtav_thread_main_cores")
    .range(0, 15);
REXCVAR_DEFINE_INT32(gtav_thread_other_cores, 0, "GTAV",
                     "Switch cores of the game's other threads, as gtav_thread_main_cores")
    .range(0, 15);

namespace {

constexpr int kBasePriority = 0x3B;
constexpr int32_t kTimeCritical = 16;
constexpr uint32_t kRenderFunction = 0x83586920;
constexpr uint32_t kParticlesFunction = 0x82EEA5B0;
constexpr uint32_t kTaskWorkerFunction = 0x8321AC08;
constexpr size_t kSoundAhead = 6;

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
  bool waited = false;
  bool particles = false;
  std::shared_ptr<std::atomic<int32_t>> cores = std::make_shared<std::atomic<int32_t>>(0);
};

std::mutex g_mutex;
std::vector<Entry> g_threads;
std::atomic<bool> g_added{false};
std::atomic<unsigned> g_audio_thread{0};
thread_local std::shared_ptr<std::atomic<int32_t>> t_cores;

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

int AudioPriority(bool ahead) {
  if (!REXCVAR_GET(gtav_thread_roles)) return kBasePriority;
  const int yields = REXCVAR_GET(gtav_thread_audio_yields);
  if (yields < 0x1C) return REXCVAR_GET(gtav_thread_audio_priority);
  return ahead ? yields : REXCVAR_GET(gtav_thread_main_priority) - 1;
}

int Wanted(Role role, bool waited, bool particles = false) {
  if (!REXCVAR_GET(gtav_thread_roles)) return kBasePriority;
  if (const int raised = REXCVAR_GET(gtav_thread_particles_priority); particles && raised >= 0x1C) return raised;
  if (waited && (role == Role::kJob || role == Role::kOther)) {
    const int waited_priority = REXCVAR_GET(gtav_thread_waited_priority);
    return waited_priority >= 0x1C ? waited_priority : REXCVAR_GET(gtav_thread_main_priority);
  }
  switch (role) {
    case Role::kMain: return REXCVAR_GET(gtav_thread_main_priority);
    case Role::kJob: return REXCVAR_GET(gtav_thread_job_priority);
    case Role::kAudio: return AudioPriority(false);
    case Role::kRender: return REXCVAR_GET(gtav_thread_render_priority);
    default: return kBasePriority;
  }
}

int32_t WantedCores(Role role) {
  switch (role) {
    case Role::kMain: return REXCVAR_GET(gtav_thread_main_cores);
    case Role::kJob: return REXCVAR_GET(gtav_thread_job_cores);
    case Role::kAudio: return REXCVAR_GET(gtav_thread_audio_cores);
    case Role::kRender: return REXCVAR_GET(gtav_thread_render_cores);
    default: return REXCVAR_GET(gtav_thread_other_cores);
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

void ApplyRoles() {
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
    e.cores->store(WantedCores(role), std::memory_order_relaxed);
    if (role == Role::kAudio && g_audio_thread.load(std::memory_order_relaxed) == e.handle) continue;
    const int want = Wanted(role, e.waited, e.particles);
    if (want != e.applied && SetPriority(e.handle, want)) e.applied = want;
    if (role == Role::kAudio) g_audio_thread.store(e.handle, std::memory_order_release);
  }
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
  t_cores = e.cores;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (e.function == kParticlesFunction) {
    e.particles = true;
    for (auto it = g_threads.rbegin(); it != g_threads.rend() && it->function == kTaskWorkerFunction; ++it) {
      it->particles = true;
      REXLOG_INFO("[thread-roles] {} works for the particles", it->name);
    }
  }
  g_threads.push_back(std::move(e));
  g_added.store(true, std::memory_order_release);
}

extern "C" void RexAppAudioQueued(size_t frames) {
  static int applied = 0;
  const unsigned thread = g_audio_thread.load(std::memory_order_acquire);
  if (!thread) return;
  const int want = AudioPriority(frames >= kSoundAhead);
  if (want != applied && SetPriority(thread, want)) applied = want;
}

extern "C" void RexAppGuestThreadWaiting() {
  gtav::MainThreadWaits();
#if REX_PLATFORM_SWITCH
  thread_local int32_t applied = 0;
  if (!t_cores) return;
  const int32_t want = t_cores->load(std::memory_order_relaxed);
  if (want == applied) [[likely]] return;
  applied = want;
  const unsigned mask = want ? unsigned(want) : RexSwitchProcessCoreMask();
  const bool set = RexSwitchSetCurrentThreadAnyCore(mask);
  REXLOG_INFO("[thread-roles] thread {:#x} runs on cores {:#x}: {}", RexSwitchCurrentThreadHandle(), mask, set);
#endif
}

namespace gtav {

void NoteWaitedThread() {
  static const bool on = REXCVAR_GET(gtav_thread_waited_raise);
  thread_local bool noted = false;
  if (!on || noted) return;
  noted = true;
  const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
  std::lock_guard<std::mutex> lock(g_mutex);
  for (Entry& e : g_threads) {
    if (e.thread.get() != thread || e.waited) continue;
    e.waited = true;
    REXLOG_INFO("[thread-roles] {} runs jobs the main thread polls for: role {}, priority {:#x} (gtav_thread_waited_raise)",
                e.name, RoleName(e.role), Wanted(e.role, true));
  }
  g_added.store(true, std::memory_order_release);
}

void TickThreadRoles() {
  using clock = std::chrono::steady_clock;
  static clock::time_point next_scan{};

  const clock::time_point now = clock::now();
  const bool added = g_added.exchange(false, std::memory_order_acq_rel);
  if (!added && now < next_scan) return;
  next_scan = now + std::chrono::milliseconds(500);
  ApplyRoles();
}

}  // namespace gtav
