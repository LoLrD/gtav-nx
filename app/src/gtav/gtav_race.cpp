#include "gtav_race.h"

#include <rex/logging.h>
#include <rex/system/xthread.h>

#include <cmath>
#include <string>

#if REX_PLATFORM_SWITCH
#include <threading_switch.h>
#else
#include <ctime>
#endif

REXCVAR_DEFINE_BOOL(gtav_nr_race, false, "GTAV",
                    "Diagnostics: each native replacement and the code it replaces take turns every 0.4 s and one call in about "
                    "8, picked at random, is timed; [race] logs both means every 10 s");

namespace gtav {
namespace {

bool OnMain() {
  thread_local const bool main = [] {
    const rex::system::XThread* thread = rex::system::XThread::GetCurrentThread();
    return thread && thread->main_thread();
  }();
  return main;
}

uint64_t Ticks() {
#if defined(__aarch64__)
  uint64_t t;
#if REX_PLATFORM_SWITCH
  asm volatile("isb\n\tmrs %0, cntpct_el0" : "=r"(t) : : "memory");
#else
  asm volatile("isb\n\tmrs %0, cntvct_el0" : "=r"(t) : : "memory");
#endif
  return t;
#else
  return 0;
#endif
}

uint64_t TicksPerSecond() {
#if defined(__aarch64__)
  uint64_t f;
  asm volatile("mrs %0, cntfrq_el0" : "=r"(f));
  return f;
#else
  return 1;
#endif
}

uint64_t TurnAt(uint64_t ticks) {
  static const uint64_t length = TicksPerSecond() * 2 / 5;
  return ticks / length;
}

uint64_t ThreadNs() {
#if REX_PLATFORM_SWITCH
  return uint64_t(RexSwitchCurrentThreadNs());
#elif defined(__APPLE__)
  return clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
#else
  return 0;
#endif
}

uint32_t NextRace() {
  static std::atomic<uint32_t> next{0};
  return next.fetch_add(1, std::memory_order_relaxed);
}

struct Mean {
  double value = 0, error = 0;
  uint64_t calls = 0;
};

}  // namespace

thread_local std::array<Race::State, Race::kRaces> Race::t_states;

Race::Race(const char* name, const char* old_name, Clock clock)
    : name_(name), old_name_(old_name), clock_(clock), index_(NextRace() % kRaces) {}

Race::Side Race::Turn(uint32_t bit) { return TurnAt(Ticks()) >> bit & 1 ? kNew : kOld; }

uint64_t Race::Now(Clock clock) { return clock == kWall ? Ticks() : ThreadNs(); }

bool Race::Run(PPCContext& ctx, uint8_t* base, PPCFunc* hook, Native native) {
  State& s = t_states[index_];
  if (s.inside == kEmpty) return true;
  if (s.inside == kOld) return false;
  if (s.inside == kNew) {
    const bool ran = native(ctx, base);
    s.gave_up |= !ran;
    return ran;
  }
  if (--s.left) return s.side == kNew && native(ctx, base);
  s.random = s.random * 1664525 + 1013904223;
  s.left = 1 + (s.random >> 28);
  s.side = Turn();
  const auto time = [&](Side side) {
    s.inside = side;
    const uint64_t from = Now(clock_);
    rex::ppc::CallGuest(hook, ctx, base);
    const uint64_t took = Now(clock_) - from;
    s.inside = kNobody;
    return took;
  };
  Group& g = groups_[OnMain() ? 0 : 1];
  g.empty_took.fetch_add(time(kEmpty), std::memory_order_relaxed);
  g.empty_calls.fetch_add(1, std::memory_order_relaxed);
  s.gave_up = false;
  const uint32_t calls = s.left;
  const uint64_t took = time(s.side);
  if (s.gave_up) g.given_up.fetch_add(1, std::memory_order_relaxed);
  Keep(s.side, took, calls);
  return true;
}

void Race::Keep(Side side, uint64_t took, uint32_t calls) {
  static const uint64_t second = TicksPerSecond();
  Group& g = groups_[OnMain() ? 0 : 1];
  g.all_calls.fetch_add(calls, std::memory_order_relaxed);
  const uint64_t now = Ticks(), turn = TurnAt(now);
  uint64_t first = 0;
  if (first_turn_.compare_exchange_strong(first, turn, std::memory_order_relaxed)) {
    first = turn;
    started_.store(now, std::memory_order_relaxed);
    reported_.store(now, std::memory_order_relaxed);
  }
  if (clock_ == kWall && took > second / 50000) {
    g.dropped.fetch_add(1, std::memory_order_relaxed);
  } else {
    Totals& t = g.turns[(turn - first) % (kTurns / 2) * 2 + (side == kNew)];
    t.calls.fetch_add(1, std::memory_order_relaxed);
    t.took.fetch_add(took, std::memory_order_relaxed);
  }
  Report(now);
}

void Race::Report(uint64_t now) {
  static const uint64_t second = TicksPerSecond();
  uint64_t last = reported_.load(std::memory_order_relaxed);
  if (now - last < 10 * second || !reported_.compare_exchange_strong(last, now, std::memory_order_relaxed)) return;
  const double ns = clock_ == kWall ? 1e9 / double(second) : 1.0;
  const double seconds = double(now - started_.load(std::memory_order_relaxed)) / double(second);
  std::string text;
  for (const bool main : {true, false}) {
    const Group& g = groups_[main ? 0 : 1];
    const uint64_t empties = g.empty_calls.load(std::memory_order_relaxed);
    const double empty = empties ? double(g.empty_took.load(std::memory_order_relaxed)) * ns / double(empties) : 0.0;
    const auto mean = [&](bool native) {
      Mean m;
      double took = 0, spread = 0;
      uint32_t turns = 0;
      for (uint32_t i = native; i < kTurns; i += 2) {
        m.calls += g.turns[i].calls.load(std::memory_order_relaxed);
        took += double(g.turns[i].took.load(std::memory_order_relaxed)) * ns;
      }
      if (!m.calls) return m;
      m.value = took / double(m.calls);
      for (uint32_t i = native; i < kTurns; i += 2) {
        const uint32_t n = g.turns[i].calls.load(std::memory_order_relaxed);
        if (!n) continue;
        const double off = double(g.turns[i].took.load(std::memory_order_relaxed)) * ns - m.value * n;
        spread += off * off;
        ++turns;
      }
      m.error = turns > 1 ? std::sqrt(spread * turns / (turns - 1)) / double(m.calls) : m.value;
      m.value -= empty;
      return m;
    };
    const Mean before = mean(false), after = mean(true);
    if (!before.calls || !after.calls) continue;
    const double change = after.value - before.value, error = std::hypot(before.error, after.error);
    const double calls = double(g.all_calls.load(std::memory_order_relaxed)) / seconds;
    text += fmt::format("{}{}: {} {:.0f} ± {:.0f} ns, the new code {:.0f} ± {:.0f} ns ({:+.1f} ± {:.1f} %), {} timed, {:.0f} calls a second, "
                        "the new code adds {:+.2f} ± {:.2f} ms a second; {} the new code gave back, timed with the old code after it; left "
                        "out: {} interrupted; {:.0f} ns of the timer taken off",
                        text.empty() ? "" : "; ", main ? "main thread" : "other threads", old_name_, before.value, before.error,
                        after.value, after.error, 100 * change / before.value, 100 * error / before.value,
                        before.calls + after.calls, calls, change * calls / 1e6, error * calls / 1e6,
                        g.given_up.load(std::memory_order_relaxed), g.dropped.load(std::memory_order_relaxed), empty);
  }
  if (!text.empty()) REXLOG_INFO("[race] {}, {}", name_, text);
}

}  // namespace gtav
