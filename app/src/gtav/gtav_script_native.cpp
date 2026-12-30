#include "gtav_script_vm.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DECLARE(int32_t, gtav_nr_check);
REXCVAR_DECLARE(int32_t, gtav_nr_check_delay);
REXCVAR_DEFINE_BOOL(gtav_nr_script, true, "GTAV", "Native interpreter of the game's scripts (sub_83525E00)");
REXCVAR_DEFINE_BOOL(gtav_nr_script_ahead, true, "GTAV",
                    "The native script interpreter asks for the memory a script used in its last recorded run before it "
                    "runs the script again");

REX_EXTERN(__imp__sub_83525E00);

namespace {

using namespace gtav::vm;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kTrails = 256, kTrailWays = 8, kTrailLines = 168, kTrailTargets = 40;
constexpr uint16_t kRecordEvery = 32;

struct alignas(64) Trail {
  uint32_t thread = 0;
  uint32_t program = 0;
  uint32_t used = 0;
  uint16_t lines = 0;
  uint16_t targets = 0;
  uint16_t age = 0;
  uint16_t next = kTrails;
  std::array<uint16_t, kTrailTargets> target;
  std::array<uint32_t, kTrailLines> line;
};

struct Trails {
  std::array<Trail, kTrails> all;
  uint32_t clock = 0;
  uint32_t last = kTrails;
};

Trails g_trails;

struct Trace : Plain {
  Trail& trail;
  uint8_t* base;
  uint32_t last = 0;
  std::array<uint32_t, 512> seen{};
  std::bitset<kTargets> called;

  Trace(Trail& t, uint8_t* b) : trail(t), base(b) { trail.lines = trail.targets = 0; }

  void Note(const uint8_t* p) {
    const uint32_t line = uint32_t(uint64_t(p - base) >> 6) + 1;
    if (line == last) return;
    last = line;
    for (uint32_t k = line * 0x9E3779B1u >> 23, way = 0; way < 8; ++way, k = (k + 1) & 511) {
      if (seen[k] == line) return;
      if (seen[k]) continue;
      seen[k] = line;
      break;
    }
    if (trail.lines < kTrailLines) trail.line[trail.lines++] = line - 1;
  }
  void Code(const uint8_t* p) { Note(p); }
  void Read(const uint8_t* p) { Note(p); }
  void Write(uint8_t* p, uint32_t) { Note(p); }
  void Call(uint32_t guest) {
    const uint32_t place = TargetPlace(guest);
    if (called[place]) return;
    called[place] = true;
    if (trail.targets < kTrailTargets) trail.target[trail.targets++] = uint16_t(place);
  }
};

template <int Locality>
inline void Ahead(const Trail& t, const uint8_t* base) {
  for (uint32_t i = 0; i < t.targets; ++i) __builtin_prefetch(&g_targets[t.target[i]], 0, Locality);
  for (uint32_t i = 0; i < t.lines; ++i) __builtin_prefetch(base + (uint64_t(t.line[i]) << 6), 0, Locality);
}

uint32_t FindTrail(uint32_t thread) {
  uint32_t oldest = kTrails;
  for (uint32_t way = 0, k = (thread >> 4) * 0x9E3779B1u >> 24; way < kTrailWays; ++way, k = (k + 1) % kTrails) {
    if (g_trails.all[k].thread == thread) return k;
    if (oldest == kTrails || g_trails.all[k].used < g_trails.all[oldest].used) oldest = k;
  }
  Trail& t = g_trails.all[oldest];
  t.thread = thread;
  t.program = 0;
  t.lines = t.targets = 0;
  t.next = kTrails;
  return oldest;
}

uint32_t RunAhead(PPCContext& ctx, uint8_t* base, const Run& run) {
  const uint32_t place = FindTrail(run.thread);
  Trail& trail = g_trails.all[place];
  trail.used = ++g_trails.clock;
  if (g_trails.last < kTrails) g_trails.all[g_trails.last].next = uint16_t(place);
  g_trails.last = place;
  Ahead<3>(trail, base);
  if (trail.next < kTrails) {
    const Trail& next = g_trails.all[trail.next];
    if (next.next < kTrails) __builtin_prefetch(&g_trails.all[next.next], 0, 2);
    Ahead<2>(next, base);
  }
  if (trail.program == run.program && ++trail.age < kRecordEvery) [[likely]] {
    Plain probe;
    return Interpret(ctx, base, run, probe, false);
  }
  trail.program = run.program;
  trail.age = 0;
  Trace probe(trail, base);
  probe.Note(Host(base, run.thread));
  probe.Note(Host(base, run.thread + kCatchPc));
  probe.Note(Host(base, run.program));
  return Interpret(ctx, base, run, probe, false);
}

struct Written {
  uint8_t* at;
  uint32_t size;
  std::array<uint8_t, 12> value;
};

struct Session {
  Run run;
  uint8_t* base;
  uint32_t natives;
  uint32_t stop = 0;
  std::vector<Written> written;
  std::vector<uint8_t> stack;
  Undo undo;
};

struct Stats {
  std::atomic<uint64_t> runs{0}, parts{0}, values{0}, different{0}, logged{0};
};

Stats g_stats;
thread_local Session* t_session = nullptr;
uint32_t g_shadow = 0, g_bridge = 0;
constexpr uint32_t kShadowNatives = 4096;
const Clock::time_point g_started = Clock::now();

void Predict(Session& s, const PPCContext& real, bool after_native) {
  PPCContext ctx = real;
  ctx.r1.u64 = s.run.frame;
  s.stop = Interpret(ctx, s.base, s.run, s.undo, after_native);
  s.written.clear();
  for (const Undo::Entry& e : s.undo.entries) {
    Written w{e.at, e.size, {}};
    std::memcpy(w.value.data(), e.at, e.size);
    s.written.push_back(w);
  }
  const uint8_t* stack = Host(s.base, s.run.stack);
  const uint32_t live = s.stop & kAtNative ? 4 * Get(Host(s.base, s.run.thread) + kSp) : 0;
  s.stack.assign(stack, stack + live);
  s.undo.Restore();
}

void Different(Session& s, const std::string& what) {
  g_stats.different.fetch_add(1);
  if (g_stats.logged.fetch_add(1) < 40)
    REXLOG_WARN("[script-vm] DIFFERENCE program {:08X} thread {:08X} pc {:06X}: {}", s.run.program, s.run.thread,
                Get(Host(s.base, s.run.thread) + kPc), what);
}

void Compare(Session& s) {
  g_stats.parts.fetch_add(1);
  g_stats.values.fetch_add(s.written.size() + s.stack.size() / 4);
  const uint8_t* stack = Host(s.base, s.run.stack);
  const uint8_t* stack_end = stack + 4 * Get(Host(s.base, s.run.thread) + kStackSize);
  for (size_t i = 0; i < s.stack.size(); i += 4)
    if (std::memcmp(s.stack.data() + i, stack + i, 4)) {
      Different(s, fmt::format("stack {} of {}: {:08X}, native {:08X}", i / 4, s.stack.size() / 4, Get(stack + i),
                               Get(s.stack.data() + i)));
      return;
    }
  for (const Written& w : s.written) {
    if (w.at >= stack && w.at < stack_end) continue;
    if (std::memcmp(w.at, w.value.data(), w.size)) {
      Different(s, fmt::format("{:08X} size {}: {:02X}{:02X}{:02X}{:02X}, native {:02X}{:02X}{:02X}{:02X}",
                               uint32_t(w.at - s.base), w.size, w.at[0], w.at[1], w.at[2], w.at[3], w.value[0],
                               w.value[1], w.value[2], w.value[3]));
      return;
    }
  }
}

void Bridge(PPCContext& ctx, uint8_t* base) {
  Session& s = *t_session;
  const uint8_t* thread = Host(base, s.run.thread);
  uint8_t* natives = Host(base, s.run.program + kNatives);
  const uint32_t pc = Get(thread + kPc);
  const uint8_t* page = Host(base, Get(Host(base, Get(Host(base, s.run.program + kCodePages)) + (pc >> kPageBits << 2))));
  const uint8_t* op = page + (pc & kPageMask);
  const uint32_t counts = op[1], index = uint32_t(op[2] << 8 | op[3]);
  const uint32_t stop = kAtNative | counts << 16 | index;
  if (s.stop != stop) Different(s, fmt::format("native call {:08X}, native interpreter {:08X}", stop, s.stop));
  const uint8_t* call = Host(base, ctx.r3.u32);
  const uint32_t args = s.run.stack + 4 * (Get(thread + kSp) - (counts >> 2));
  if (ctx.r3.u32 != s.run.frame + kCall || Get(call + kCallResult) != (counts & 3 ? args : 0) ||
      Get(call + kCallCount) != counts >> 2 || Get(call + kCallArgs) != args || Get(call + kCallVectors))
    Different(s, "call record");
  Compare(s);
  Put(natives, s.natives);
  t_session = nullptr;
  rex::ppc::CallGuest(rex::runtime::ResolveIndirectFunction(Get(Host(base, s.natives + 4 * index))), ctx, base);
  t_session = &s;
  if (Get(thread + kState)) return;
  Put(natives, g_shadow);
  ctx.fpscr.disableFlushMode();
  Predict(s, ctx, true);
}

void RunChecked(PPCContext& ctx, uint8_t* base, const Run& run) {
  if (!g_shadow) {
    g_bridge = rex::system::kernel_state()->function_dispatcher()->AllocateThunk(&Bridge, 0);
    g_shadow = rex::system::kernel_state()->memory()->SystemHeapAlloc(4 * kShadowNatives);
    for (uint32_t i = 0; i < kShadowNatives; ++i) Put(Host(base, g_shadow + 4 * i), g_bridge);
  }
  uint8_t* natives = Host(base, run.program + kNatives);
  Session s{.run = run, .base = base, .natives = Get(natives)};
  Session* const outer = t_session;
  ctx.fpscr.disableFlushMode();
  Predict(s, ctx, false);
  t_session = &s;
  Put(natives, g_shadow);
  __imp__sub_83525E00(ctx, base);
  Put(natives, s.natives);
  t_session = outer;
  g_stats.runs.fetch_add(1);
  if (!(s.stop & kAtNative)) {
    if (s.stop != ctx.r3.u32) Different(s, fmt::format("result {}, native {}", ctx.r3.u32, s.stop));
    Compare(s);
  } else if (!ctx.r3.u32) {
    Different(s, "ended before a native call");
  }
  static Clock::time_point reported = Clock::now();
  if (Clock::now() - reported < std::chrono::seconds(10)) return;
  reported = Clock::now();
  REXLOG_INFO("[script-vm] {} runs, {} parts between native calls, {} values compared, {} differences",
              g_stats.runs.load(), g_stats.parts.load(), g_stats.values.load(), g_stats.different.load());
}

bool CheckNow(const Run& run, uint8_t* base) {
  static uint32_t tick = 0;
  const int32_t every = REXCVAR_GET(gtav_nr_check);
  return every > 0 && ++tick % uint32_t(every) == 0 &&
         Clock::now() - g_started >= std::chrono::seconds(REXCVAR_GET(gtav_nr_check_delay)) &&
         Get(Host(base, run.program) + kNativeCount) <= kShadowNatives;
}

bool Fits(uint8_t* base, const Run& run) {
  return !(run.stack & 3) && int32_t(Get(Host(base, run.thread) + kSp)) > 0;
}

}  // namespace

REX_HOOK_RAW(sub_83525E00) {
  const Run run{ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r1.u32 - kFrame};
  if (REXCVAR_GET(gtav_nr_script) && REXCVAR_GET(gtav_native_rewrites) && Fits(base, run)) [[likely]] {
    if (CheckNow(run, base)) [[unlikely]] {
      RunChecked(ctx, base, run);
      return;
    }
    const uint32_t caller = ctx.r1.u32;
    Put(Host(base, run.frame), caller);
    ctx.r1.u64 = run.frame;
    uint32_t state;
    if (REXCVAR_GET(gtav_nr_script_ahead)) {
      state = RunAhead(ctx, base, run);
    } else {
      Plain probe;
      state = Interpret(ctx, base, run, probe, false);
    }
    ctx.r1.u64 = caller;
    ctx.r3.u64 = state;
    return;
  }
  __imp__sub_83525E00(ctx, base);
}
