#include "gtav_own_tasks.h"
#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xevent.h>
#include <rex/system/xmemory.h>
#include <rex/system/xthread.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>

REXCVAR_DEFINE_BOOL(gtav_main_runs_own_tasks, false, "GTAV",
                    "The main thread runs the wheel, physics and world cloth tasks it has come to wait for itself when no "
                    "worker of the task manager has started them yet, instead of sleeping until one does");
REXCVAR_DECLARE(bool, gtav_diag_pool_jobs);

REX_EXTERN(__imp__RtlEnterCriticalSection);
REX_EXTERN(__imp__RtlLeaveCriticalSection);
REX_EXTERN(__imp__sub_8321CEE0);
REX_EXTERN(__imp__sub_8321E5A8);

namespace {
using namespace gtav::guest;

constexpr uint32_t Data(uint32_t high, uint32_t low) { return (high << 16) + low; }

constexpr uint32_t kFreeTask = Data(0x8321, 0xCD70);
constexpr uint32_t kWaitForObject = Data(0x8378, 0xF1C8);
constexpr uint32_t kNothing = Data(0x8221, 0x0400);
constexpr uint32_t kSchedulers = Data(0x83D1, 0x3D18);
constexpr uint32_t kSchedulerCount = 64;
constexpr uint32_t kQueue = 8;
constexpr uint32_t kSlots = 512;
constexpr uint32_t kLock = 2048, kTaken = 2084, kQueued = 2088;
constexpr uint32_t kTaskBytes = 160;
constexpr uint32_t kFunction = 4, kParameters = 8, kDone = 156;
constexpr uint32_t kParameterBytes = 148, kScratch = 56;
constexpr uint32_t kFrame = 288, kFrameParameters = 120;
constexpr uint32_t kMost = 64;
constexpr int64_t kLogEvery = 10000000000;

struct Place {
  uint32_t function;
  const char* name;
  uint64_t waits = 0, tasks = 0, unstarted = 0;
  int64_t ran_ns = 0, waited_ns = 0;
};

std::array<Place, 5> g_places{{{Data(0x82E7, 0x3860), "wheels"},
                               {Data(0x833B, 0x9AD8), "physics objects"},
                               {Data(0x833C, 0xB750), "physics pairs"},
                               {Data(0x833B, 0x92F0), "physics results"},
                               {Data(0x835F, 0xCAF0), "cloth of the world"}}};

int64_t Now() {
  return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool OnMain() {
  thread_local const bool main = [] {
    const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
    return thread && thread->main_thread();
  }();
  return main;
}

Place* PlaceOf(uint8_t* base, uint32_t task) {
  const uint32_t function = Get(Host(base, task + kFunction));
  for (Place& p : g_places)
    if (p.function == function) return &p;
  return nullptr;
}

uint32_t EmptyTask(uint8_t* base) {
  static const uint32_t empty = [base] {
    auto* const state = rex::system::kernel_state();
    const uint32_t task = state->memory()->SystemHeapAlloc(kTaskBytes);
    auto* const done = new rex::system::XEvent(state);
    done->Initialize(false, false);
    std::memset(Host(base, task), 0, kTaskBytes);
    Put(Host(base, task + kFunction), kNothing);
    Put(Host(base, task + kDone), done->handle());
    return task;
  }();
  return empty;
}

bool InQueue(PPCContext& ctx, uint8_t* base, uint32_t task, bool take) {
  const uint32_t empty = take ? EmptyTask(base) : 0;
  const uint32_t schedulers = Get(Host(base, kSchedulers + kSchedulerCount));
  for (uint32_t i = 0; i < schedulers; ++i) {
    const uint32_t queue = Get(Host(base, kSchedulers + 4 * i)) + kQueue;
    if (!__atomic_load_n(reinterpret_cast<const uint32_t*>(Host(base, queue + kQueued)), __ATOMIC_ACQUIRE)) continue;
    ctx.r3.u64 = queue + kLock;
    __imp__RtlEnterCriticalSection(ctx, base);
    const uint32_t taken = Get(Host(base, queue + kTaken)), queued = Get(Host(base, queue + kQueued));
    bool found = false;
    for (uint32_t k = 1; k <= queued && !found; ++k) {
      const uint32_t slot = queue + 4 * ((taken + k) % kSlots);
      found = Get(Host(base, slot)) == task;
      if (!found || !take) continue;
      Put(Host(base, slot), empty);
      Mark(base, slot, 4);
    }
    ctx.r3.u64 = queue + kLock;
    __imp__RtlLeaveCriticalSection(ctx, base);
    if (found) return true;
  }
  return false;
}

void RunHere(PPCContext& ctx, uint8_t* base, uint32_t task) {
  const uint32_t caller = ctx.r1.u32, frame = caller - kFrame, parameters = frame + kFrameParameters;
  Put(Host(base, frame), caller);
  std::memcpy(Host(base, parameters), Host(base, task + kParameters), kParameterBytes);
  Put(Host(base, parameters + kScratch), 0);
  ctx.r1.u64 = frame;
  ctx.r3.u64 = parameters;
  CallGuest(ctx, base, Get(Host(base, task + kFunction)));
  ctx.r1.u64 = caller;
}

void Log(int64_t now) {
  static int64_t logged = now;
  if (now - logged < kLogEvery) return;
  logged = now;
  std::string line;
  for (Place& p : g_places) {
    if (p.waits)
      line += fmt::format(" {}: {} waits for {} tasks, {} not started, {} started by a worker, {:.1f} ms in all, {:.1f} ms of "
                          "them running tasks here;", p.name, p.waits, p.tasks, p.unstarted, p.tasks - p.unstarted,
                          double(p.waited_ns) / 1e6, double(p.ran_ns) / 1e6);
    p = {p.function, p.name};
  }
  REXLOG_INFO("[own-tasks] 10 s, gtav_main_runs_own_tasks {}:{}", REXCVAR_GET(gtav_main_runs_own_tasks), line);
}

bool RunOwnTasks(PPCContext& ctx, uint8_t* base, uint32_t count, const uint8_t* tasks) {
  static const bool diag = REXCVAR_GET(gtav_diag_pool_jobs);
  const bool take = REXCVAR_GET(gtav_main_runs_own_tasks);
  if ((!take && !diag) || count == 0 || count > kMost) return false;
  std::array<uint32_t, kMost> own;
  Place* place = nullptr;
  for (uint32_t i = 0; i < count; ++i) {
    own[i] = Get(tasks + 4 * i);
    if (own[i] && !(place = PlaceOf(base, own[i]))) return false;
  }
  if (!place) return false;
  const int64_t from = diag ? Now() : 0;
  std::array<bool, kMost> ran{};
  for (uint32_t i = 0; i < count; ++i) {
    if (!own[i]) continue;
    ++place->tasks;
    if (!InQueue(ctx, base, own[i], take)) continue;
    ++place->unstarted;
    if (!take) continue;
    const int64_t began = diag ? Now() : 0;
    RunHere(ctx, base, own[i]);
    ran[i] = true;
    if (diag) place->ran_ns += Now() - began;
  }
  for (uint32_t i = 0; i < count; ++i) {
    if (!own[i]) continue;
    if (!ran[i]) {
      ctx.r3.u64 = Get(Host(base, own[i] + kDone));
      ctx.r4.s64 = -1;
      CallGuest(ctx, base, kWaitForObject);
    }
    ctx.r3.u64 = own[i];
    CallGuest(ctx, base, kFreeTask);
  }
  ++place->waits;
  if (diag) {
    const int64_t now = Now();
    place->waited_ns += now - from;
    Log(now);
  }
  return true;
}

}  // namespace

namespace gtav {

void WaitForTask(PPCContext& ctx, uint8_t* base) {
  uint8_t task[4];
  Put(task, ctx.r3.u32);
  if (!OnMain() || !RunOwnTasks(ctx, base, 1, task)) __imp__sub_8321CEE0(ctx, base);
}

void WaitForTasks(PPCContext& ctx, uint8_t* base) {
  if (!OnMain() || !RunOwnTasks(ctx, base, ctx.r3.u32, Host(base, ctx.r4.u32))) __imp__sub_8321E5A8(ctx, base);
}

}  // namespace gtav
