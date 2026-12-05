#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#if defined(__APPLE__) || (defined(__linux__) && !defined(__ANDROID__))
#include <sys/resource.h>
#include <time.h>
#define GTAV_GAME_CPU_CLOCK 1
#elif defined(__SWITCH__)
#include <switch.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_game_cpu_times, false, "GTAV",
                    "Diagnostic: log the CPU time per frame of the game's main thread systems, worker jobs and "
                    "scripts every 300 frames");
REXCVAR_DEFINE_INT32(gtav_slow_call_ms, 0, "GTAV",
                     "Diagnostic: log every call of a timed game system that takes longer than this many ms of wall "
                     "time (0 = off)");

namespace gtav {
namespace {

enum Slot {
  kFrame,
  kWorld,
  kEntities,
  kPhysics,
  kScripts,
  kPreRender,
  kCamera,
  kAnimRoot,
  kAnimBlend,
  kAnimClip,
  kAnimMove,
  kAnimCopy,
  kAnimComponents,
  kAnimPhysicsTask,
  kScan,
  kScanEntities,
  kScanSetup,
  kScanJobs,
  kPhysicsTask,
  kPhysicsTask2,
  kGlassTask,
  kGlassTask2,
  kLoadCaller,
  kSlots
};

constexpr const char* kSlotNames[kSlots] = {
    "frame",     "world",     "entities",  "physics",   "scripts",   "prerender",  "camera",     "anim.root",
    "anim.blend", "anim.clip", "anim.move", "anim.copy", "anim.comp", "anim.phys",  "scan",       "scan.ents",
    "scan.setup", "scan.jobs", "phys.task", "phys.task2", "glass.task", "glass.task2", "load.caller"};

constexpr uint32_t kReportFrames = 300;
constexpr uint32_t kScriptName = 104;

std::array<std::atomic<uint64_t>, kSlots> g_ns{};
std::array<std::atomic<uint64_t>, kSlots> g_calls{};
uint32_t g_frames = 0;
std::map<uint32_t, uint64_t> g_script_ns;
std::map<uint32_t, std::string> g_script_names;

uint64_t ThreadNs() {
#ifdef GTAV_GAME_CPU_CLOCK
  timespec t{};
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_nsec);
#elif defined(__SWITCH__)
  u64 ticks = 0;
  svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX);
  return ticks * 625 / 12;
#else
  return 0;
#endif
}

uint64_t ProcessNs() {
#ifdef GTAV_GAME_CPU_CLOCK
  rusage u{};
  getrusage(RUSAGE_SELF, &u);
  return (uint64_t(u.ru_utime.tv_sec) + uint64_t(u.ru_stime.tv_sec)) * 1000000000ull +
         (uint64_t(u.ru_utime.tv_usec) + uint64_t(u.ru_stime.tv_usec)) * 1000ull;
#else
  return 0;
#endif
}

struct Timed {
  Slot slot;
  uint64_t at;
  std::chrono::steady_clock::time_point wall_at{};
  explicit Timed(Slot s) : slot(s), at(REXCVAR_GET(gtav_game_cpu_times) ? ThreadNs() : 0) {
    if (REXCVAR_GET(gtav_slow_call_ms) > 0) wall_at = std::chrono::steady_clock::now();
  }
  ~Timed() {
    if (wall_at != std::chrono::steady_clock::time_point{}) {
      const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - wall_at).count();
      if (ms > REXCVAR_GET(gtav_slow_call_ms)) REXLOG_INFO("[game-cpu] slow {} {:.1f} ms", kSlotNames[slot], ms);
    }
    if (!at) return;
    g_ns[slot].fetch_add(ThreadNs() - at, std::memory_order_relaxed);
    g_calls[slot].fetch_add(1, std::memory_order_relaxed);
  }
};

std::string ScriptReport() {
  std::vector<std::pair<uint64_t, uint32_t>> order;
  for (const auto& [thread, ns] : g_script_ns) order.emplace_back(ns, thread);
  std::sort(order.rbegin(), order.rend());
  std::string line;
  for (size_t i = 0; i < order.size() && i < 16; i++)
    line += fmt::format(" {} {:.2f}", g_script_names[order[i].second], order[i].first / 1e6 / kReportFrames);
  g_script_ns.clear();
  return line;
}

void Report() {
  static uint64_t process_at = ProcessNs();
  static auto wall_at = std::chrono::steady_clock::now();
  const uint64_t process = ProcessNs();
  const auto wall = std::chrono::steady_clock::now();
  std::string line;
  for (int s = 0; s < kSlots; s++) {
    const uint64_t ns = g_ns[s].exchange(0, std::memory_order_relaxed);
    const uint64_t calls = g_calls[s].exchange(0, std::memory_order_relaxed);
    if (calls)
      line += fmt::format(" {} {:.2f}/{:.0f}", kSlotNames[s], ns / 1e6 / kReportFrames, double(calls) / kReportFrames);
  }
  REXLOG_INFO("[game-cpu] per frame: {:.1f} fps, process CPU {:.2f} ms | ms/calls:{} | scripts ms:{}",
              kReportFrames / std::chrono::duration<double>(wall - wall_at).count(),
              (process - process_at) / 1e6 / kReportFrames, line, ScriptReport());
  process_at = process;
  wall_at = wall;
}

}  // namespace

void NativeAnimCopy(PPCContext& ctx, uint8_t* base);

}  // namespace gtav

#define GTAV_TIMED_HOOK(address, slot) \
  REX_EXTERN(__imp__sub_##address);    \
  REX_HOOK_RAW(sub_##address) {        \
    gtav::Timed timed(gtav::slot);     \
    __imp__sub_##address(ctx, base);   \
  }

GTAV_TIMED_HOOK(8283E9A0, kWorld)
GTAV_TIMED_HOOK(8282C548, kEntities)
GTAV_TIMED_HOOK(825A2860, kPhysics)
GTAV_TIMED_HOOK(8293B258, kScripts)
GTAV_TIMED_HOOK(8231EE68, kPreRender)
GTAV_TIMED_HOOK(82376EB8, kCamera)
GTAV_TIMED_HOOK(834515C8, kAnimRoot)
GTAV_TIMED_HOOK(83446330, kAnimBlend)
GTAV_TIMED_HOOK(8343DE80, kAnimClip)
GTAV_TIMED_HOOK(8344AFF8, kAnimMove)
REX_HOOK_RAW(sub_83449860) {
  gtav::Timed timed(gtav::kAnimCopy);
  gtav::NativeAnimCopy(ctx, base);
}
GTAV_TIMED_HOOK(834445B0, kAnimComponents)
GTAV_TIMED_HOOK(83412060, kAnimPhysicsTask)
GTAV_TIMED_HOOK(835A0950, kScan)
GTAV_TIMED_HOOK(8359B3F8, kScanEntities)
GTAV_TIMED_HOOK(835A20E0, kScanSetup)
GTAV_TIMED_HOOK(8359C820, kScanJobs)
GTAV_TIMED_HOOK(833CE9D0, kPhysicsTask)
GTAV_TIMED_HOOK(833CB750, kPhysicsTask2)
GTAV_TIMED_HOOK(8316BFA8, kGlassTask)
GTAV_TIMED_HOOK(831618C0, kGlassTask2)
GTAV_TIMED_HOOK(827D6DD0, kLoadCaller)

REX_EXTERN(__imp__sub_82927BE0);
REX_HOOK_RAW(sub_82927BE0) {
  if (const int32_t slow = REXCVAR_GET(gtav_slow_call_ms); slow > 0 && !REXCVAR_GET(gtav_game_cpu_times)) {
    const uint32_t thread = ctx.r3.u32;
    const auto at = std::chrono::steady_clock::now();
    __imp__sub_82927BE0(ctx, base);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - at).count();
    if (ms > slow)
      REXLOG_INFO("[game-cpu] slow script {} {:.1f} ms", reinterpret_cast<const char*>(base + thread + gtav::kScriptName),
                  ms);
    return;
  }
  if (!REXCVAR_GET(gtav_game_cpu_times)) {
    __imp__sub_82927BE0(ctx, base);
    return;
  }
  const uint32_t thread = ctx.r3.u32;
  const uint64_t at = gtav::ThreadNs();
  __imp__sub_82927BE0(ctx, base);
  gtav::g_script_ns[thread] += gtav::ThreadNs() - at;
  gtav::g_script_names[thread] = reinterpret_cast<const char*>(base + thread + gtav::kScriptName);
}

REX_EXTERN(__imp__sub_82235A80);
REX_HOOK_RAW(sub_82235A80) {
  {
    gtav::Timed timed(gtav::kFrame);
    __imp__sub_82235A80(ctx, base);
  }
  if (++gtav::g_frames % gtav::kReportFrames == 0 && REXCVAR_GET(gtav_game_cpu_times)) gtav::Report();
}
