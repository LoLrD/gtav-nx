// tabletennis-nx (2026-12-27): the hand-written natives of cpu/hot/natives (one body of each in the program), and the in-run
// timing of each against the machine copy it replaces.
//
// tabletennis_native_timing: every other call of each native (a coin of the call count's bits, so that no rhythm of the
// game's own is measured) goes to the machine copy instead, and both are timed with the system counter. Same run, same
// code layout, same caches: the only fair comparison on the console. A line for each native every 10 seconds:
//   [natives] timing sub_X: native N calls, A us each; copy M calls, B us each; x R; native share of the process's CPU
#include "cpu/hot/natives/tt_native_prelude.h"
#include "cpu/hot/natives/tt_native_list.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <atomic>
#include <bit>
#include <chrono>

#include "cpu/hot/natives/tt_native_all.h"

#include "cpu/banjo_hot_guest.h"
#include "cpu/tabletennis_replay.h"
#include "cpu/hot/banjo_hand_natives.h"

REXCVAR_DEFINE_BOOL(tabletennis_native_timing, false, "TableTennis",
                    "Diagnostic: every other call of each hand-written native of cpu/hot/natives runs its machine copy instead, "
                    "both are timed, and the log gets a line for each every 10 seconds")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

namespace banjo::hand::tt {

namespace {

inline uint64_t Ticks() noexcept {
#if defined(__aarch64__)
  uint64_t t;
  __asm__ volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(t));
  return t;
#else
  return uint64_t(std::chrono::steady_clock::now().time_since_epoch().count());
#endif
}
constexpr double kTicksPerUs = [] {
#if defined(__aarch64__)
  return 19.2;
#else
  return double(std::chrono::steady_clock::period::den) / std::chrono::steady_clock::period::num / 1e6;
#endif
}();

struct alignas(64) Tally {
  std::atomic<uint64_t> calls{0}, native_ticks{0}, native_calls{0}, copy_ticks{0}, copy_calls{0}, declined{0};
};
#define TT_ONE(ID) +1
constexpr uint32_t kCount = 0 TT_NATIVES(TT_ONE);
#undef TT_ONE
enum : uint32_t {
#define TT_INDEX(ID) kI##ID,
  TT_NATIVES(TT_INDEX)
#undef TT_INDEX
};
constexpr uint32_t kIds[kCount] = {
#define TT_ID(ID) 0x##ID##u,
    TT_NATIVES(TT_ID)
#undef TT_ID
};
Tally g_tally[kCount];
thread_local uint64_t t_copy = 0;  // bit k: this thread is inside native k's machine copy (its door declines, the copy runs)
thread_local uint32_t t_depth = 0;  // inside a timed call: what it calls is in its time already
std::atomic<uint64_t> g_last{0};
// Read once: 0 not read yet, 1 off, 2 on; 3: the replay.
uint8_t g_timing = 0;

[[gnu::noinline, gnu::cold]] void Line() {
  static std::atomic_flag busy = ATOMIC_FLAG_INIT;
  if (busy.test_and_set(std::memory_order_acquire)) return;
  const uint64_t now = Ticks(), last = g_last.exchange(now, std::memory_order_relaxed);
  const double wall_us = last ? double(now - last) / kTicksPerUs : 0;
  double both = 0;
  if (last) {
    for (uint32_t k = 0; k < kCount; ++k) {
      Tally& t = g_tally[k];
      const double nt = double(t.native_ticks.exchange(0)) / kTicksPerUs, ct = double(t.copy_ticks.exchange(0)) / kTicksPerUs;
      const uint64_t nc = t.native_calls.exchange(0), cc = t.copy_calls.exchange(0), d = t.declined.exchange(0);
      if (!nc && !cc && !d) continue;
      const double a = nc ? nt / double(nc) : 0, b = cc ? ct / double(cc) : 0;
      both += nt + ct;
      REXLOG_INFO("[natives] timing sub_{:08X}: native {} calls, {:.2f} us each; copy {} calls, {:.2f} us each; x{:.2f}; {:.2f} % "
                  "of a core{}",
                  kIds[k], nc, a, cc, b, a > 0 ? b / a : 0, (nt + ct) / wall_us * 100,
                  d ? fmt::format("; DECLINED {}", d) : std::string());
    }
    REXLOG_INFO("[natives] timing: these functions together {:.1f} % of a core over {:.1f} s", both / wall_us * 100, wall_us / 1e6);
  }
  busy.clear(std::memory_order_release);
}

// What a refused call was given, the first 12 of each native: the case nobody wrote down, named by the game itself. (A native refuses
// before it changes anything, so these are the arguments.)
[[gnu::noinline, gnu::cold]] void Refused(uint32_t k, const PPCContext& c) {
  static std::atomic<uint32_t> said[kCount];
  if (g_tally[k].declined.fetch_add(1, std::memory_order_relaxed); said[k].fetch_add(1, std::memory_order_relaxed) >= 12) return;
  REXLOG_INFO("[natives] sub_{:08X} refused: lr {:08X} r3 {:08X} r4 {:08X} r5 {:08X} r6 {:08X} r7 {:08X} r8 {:08X} r9 {:08X} r10 {:08X} f1 {} "
              "({:016X}) f2 {}",
              kIds[k], uint32_t(c.lr), c.r3.u32, c.r4.u32, c.r5.u32, c.r6.u32, c.r7.u32, c.r8.u32, c.r9.u32, c.r10.u32, c.f1.f64,
              std::bit_cast<uint64_t>(c.f1.f64), c.f2.f64);
}

// Nested natives (one that calls another's function for real) are not timed apart: the outer time holds them.
[[gnu::noinline]] bool Timed(uint32_t k, PPCContext& ctx, uint8_t* base, bool (*native)(PPCContext&, uint8_t*),
                             void (*copy)(PPCContext&, uint8_t*)) {
  Tally& t = g_tally[k];
  if (t_copy >> k & 1) return false;  // the copy asked for below: its own door
  if (g_timing == 3) return native(ctx, base);  // the replay (tabletennis_replay.cpp) measures by itself
  const uint64_t n = t.calls.fetch_add(1, std::memory_order_relaxed);
  if (t_depth) {
    // Its refusals count all the same: sub_82341EF0 sent nearly every call to its copy here, and no line said so (2026-12-27).
    const bool done = native(ctx, base);
    if (!done) [[unlikely]] Refused(k, ctx);
    return done;
  }
  const bool use_native = std::popcount(n * 0x9E3779B97F4A7C15ull >> 40) & 1;
  ++t_depth;
  if (use_native) {
    const uint64_t a = Ticks();
    const bool done = native(ctx, base);
    const uint64_t b = Ticks();
    --t_depth;
    if (!done) [[unlikely]] {
      Refused(k, ctx);
      return false;
    }
    t.native_ticks.fetch_add(b - a, std::memory_order_relaxed);
    t.native_calls.fetch_add(1, std::memory_order_relaxed);
  } else {
    t_copy |= 1ull << k;
    const uint64_t a = Ticks();
    copy(ctx, base);
    const uint64_t b = Ticks();
    t_copy &= ~(1ull << k);
    --t_depth;
    t.copy_ticks.fetch_add(b - a, std::memory_order_relaxed);
    t.copy_calls.fetch_add(1, std::memory_order_relaxed);
  }
  if ((n & 0x3F) == 0 && double(Ticks() - g_last.load(std::memory_order_relaxed)) > 1e7 * kTicksPerUs) Line();
  return true;
}

// The in-run A/B of whole halves (banjo_renut_ab_target, tools/ab_halves.py): what a native does for its thread and the process,
// cache effects on the code around it included, which Timed cannot see. 900: all natives of the list; 901 + k: the k-th alone.
constexpr int kAbAll = 900;
[[gnu::always_inline]] inline bool AbOff(uint32_t k) {
  const int off = ::banjo::renut_gpu::g_ab_off_plain;
  return off >= kAbAll && (off == kAbAll || off == kAbAll + 1 + int(k));
}

bool TimingInit() { return REXCVAR_GET(tabletennis_native_timing); }
[[gnu::noinline, gnu::cold]] bool TimingFirst() {
  g_timing = TimingInit() ? 2 : 1;
  return g_timing == 2;
}
[[gnu::always_inline]] inline bool Timing() {
  if (g_timing == 1) [[likely]] return false;
  return g_timing >= 2 || TimingFirst();
}

}  // namespace
}  // namespace banjo::hand::tt

#define TT_CALL(ID)                                                                                                 \
  REX_EXTERN(sub_##ID);                                                                                             \
  namespace banjo::hand::tt {                                                                                       \
  bool Call_##ID(PPCContext& ctx, uint8_t* base) {                                                                  \
    if (AbOff(kI##ID)) [[unlikely]] return false;                                                                   \
    if (Timing()) [[unlikely]]                                                                                      \
      return Timed(                                                                                                 \
          kI##ID, ctx, base, [](PPCContext& c, uint8_t* b) { return ::tt::native::n_##ID(c, b); },                   \
          [](PPCContext& c, uint8_t* b) { sub_##ID(c, b); });                                                       \
    return ::tt::native::n_##ID(ctx, base);                                                                         \
  }                                                                                                                 \
  }
TT_NATIVES(TT_CALL)

namespace banjo::hand::tt {
bool g_replay_declined = false, g_replaying = false;
const ReplayEntry* ReplayEntries(uint32_t& count) {
  g_timing = 3;
  // The copy: with every native of the list off, as the game ran before there were any.
#define TT_ENTRY(ID)                                                                                                \
  {0x##ID##u, [](PPCContext& c, uint8_t* b) { g_replay_declined = !Call_##ID(c, b); },                               \
   [](PPCContext& c, uint8_t* b) {                                                                                  \
     t_copy = ~0ull;                                                                                                \
     sub_##ID(c, b);                                                                                                \
     t_copy = 0;                                                                                                    \
   }},
  static const ReplayEntry entries[] = {TT_NATIVES(TT_ENTRY)};
#undef TT_ENTRY
  count = kCount;
  return entries;
}
}  // namespace banjo::hand::tt
