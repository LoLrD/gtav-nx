#include "gtav_adaptive.h"

#include "gtav_adaptive_rule.h"
#include "gtav_cutscene.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <atomic>
#include <chrono>

REXCVAR_DEFINE_INT32(gtav_adaptive, 0, "GTAV",
                     "Leave out more optional work while the game misses its frame rate, and put it back once it holds "
                     "it: the most steps it may take, 0 = off, 3 = all. The steps update the far sun shadow and the "
                     "reflections less often, give fewer distant people and cars full updates, then lower the draw "
                     "distance and the density. A setting kept as on the Xbox 360 is not touched; not in cutscenes")
    .range(0, gtav::adaptive::kMaxLevel);
REXCVAR_DEFINE_INT32(gtav_adaptive_fps, 30, "GTAV", "The frame rate gtav_adaptive tries to hold").range(20, 60);

namespace gtav::adaptive {
namespace {

std::atomic<int> g_level{0};
std::atomic<float> g_distance{1.0f};

}  // namespace

void Frame(const uint8_t* base) {
  using Clock = std::chrono::steady_clock;
  static Rule rule;
  static Clock::time_point last{};
  const auto now = Clock::now();
  const double ms = last == Clock::time_point{} ? 0.0 : std::chrono::duration<double, std::milli>(now - last).count();
  last = now;
  if (CutscenePlaying(base)) return;
  const int before = rule.level();
  const int level = rule.Frame(ms, 1000.0 / REXCVAR_GET(gtav_adaptive_fps), REXCVAR_GET(gtav_adaptive));
  if (level != before) {
    g_level.store(level, std::memory_order_relaxed);
    REXLOG_INFO("[adaptive] level {} -> {} (calm wait {:.0f} s)", before, level, rule.wait_ms() / 1000.0);
  }
  const float distance = g_distance.load(std::memory_order_relaxed);
  if (distance != DistanceTarget(level))
    g_distance.store(StepDistance(distance, level), std::memory_order_relaxed);
}

int Level() { return g_level.load(std::memory_order_relaxed); }

float DistanceFactor() { return g_distance.load(std::memory_order_relaxed); }

}  // namespace gtav::adaptive
