// gtav_adaptive: when the levels go up and down, and what they leave of the settings (gtav_adaptive_rule.h).
//   clang++ -std=c++20 -O2 -I app/src tools/tests/gtav_adaptive_rule_test.cpp -o adaptive_test && ./adaptive_test
#include "gtav/gtav_adaptive_rule.h"

#include <cmath>
#include <cstdio>
#include <functional>

using namespace gtav::adaptive;

namespace {

constexpr double kTarget = 1000.0 / 30.0;
int g_bad = 0;

void Check(bool ok, const char* what) {
  if (!ok) std::printf("FAIL: %s\n", what), ++g_bad;
}

struct Result {
  int changes = 0, highest = 0, last = 0;
  double mean_ms = 0.0;
};

// Frames for `seconds`; cost(t, level) is the work of a frame in ms, shown at whole 60 Hz refreshes, 30 fps at most.
Result Run(Rule& rule, double seconds, const std::function<double(double, int)>& cost, int max_level = kMaxLevel) {
  Result r;
  double t = 0.0;
  int n = 0, level = rule.level();
  while (t < seconds * 1000.0) {
    const double refreshes = std::max(2.0, std::ceil(cost(t / 1000.0, level) / (kTarget / 2.0)));
    const double ms = refreshes * kTarget / 2.0;
    t += ms, ++n;
    const int now = rule.Frame(ms, kTarget, max_level);
    r.changes += now != level;
    level = now;
    r.highest = std::max(r.highest, level);
  }
  r.last = level;
  r.mean_ms = t / n;
  return r;
}

}  // namespace

int main() {
  {
    Rule rule;
    const Result r = Run(rule, 60, [](double, int) { return 30.0; });
    Check(r.changes == 0 && r.last == 0, "a scene that holds 30 stays at level 0");
  }
  {
    Rule rule;
    int frame = 0;
    const Result r = Run(rule, 60, [&](double, int) { return ++frame % 60 == 0 ? 120.0 : 30.0; });
    Check(r.changes == 0, "one 120 ms hitch every two seconds changes nothing");
  }
  {
    Rule rule;
    const Result r = Run(rule, 30, [](double t, int) { return t > 10.0 && t < 10.05 ? 4000.0 : 30.0; });
    Check(r.changes == 0, "a load changes nothing");
  }
  const auto chase = [](double, int level) { return 48.0 * (1.0 - 0.12 * level); };  // fits from level 3
  {
    Rule rule;
    const Result r = Run(rule, 3, chase);
    Check(r.last == 3, "a 20 fps scene is at level 3 within 3 s");
    const Result off = Run(rule = Rule{}, 60, chase, 0), on = Run(rule = Rule{}, 60, chase);
    std::printf("chase: %.1f fps with gtav_adaptive off, %.1f on (simulated)\n", 1000 / off.mean_ms, 1000 / on.mean_ms);
    Check(off.changes == 0 && off.highest == 0, "off: always level 0");
    Check(on.mean_ms < off.mean_ms, "on: shorter frames in a scene the levels can help");
  }
  {
    Rule rule;
    const Result r = Run(rule, 600, chase);
    std::printf("ten minutes at a load only level 3 holds: %d changes\n", r.changes);
    Check(r.changes <= 40, "failed trials get rarer");
    const Result calm = Run(rule, 120, [](double, int) { return 25.0; });
    Check(calm.last == 0, "back at level 0 after the scene calms down");
    Check(rule.wait_ms() == Rule::kFirstWaitMs, "and the wait is short again");
  }
  {
    Rule rule;
    const Result r = Run(rule, 20, [](double, int) { return 90.0; }, 1);
    Check(r.highest == 1, "never above gtav_adaptive");
    Check(rule.Frame(33.3, kTarget, 0) == 0, "turned off in play: level 0 at once");
  }
  for (int level = 0; level <= kMaxLevel; ++level) {
    Check(Every(1, level) == 1 && Density(100, level) == 100 && PedUpdates(0, level) == 0 &&
              VehicleBudget(100, level) == 100,
          "settings as on the Xbox 360 are not touched");
    Check(Density(50, level) >= 10 && VehicleBudget(60, level) >= 30 && PedUpdates(12, level) >= 4, "the floors hold");
    Check(VehicleBudget(30, level) == 30 && PedUpdates(2, level) == 2, "never more than configured");
  }
  Check(Every(2, 0) == 2 && Density(50, 0) == 50 && PedUpdates(12, 0) == 12 && VehicleBudget(60, 0) == 60 &&
            DistanceTarget(0) == 1.0f,
        "level 0 is what is configured");
  float d = 1.0f;
  for (int i = 0; i < 100; ++i) d = StepDistance(d, 3);
  Check(d == DistanceTarget(3), "the distance arrives");
  for (int i = 0; i < 100; ++i) d = StepDistance(d, 0);
  Check(d == 1.0f, "and comes back to exactly 1");
  std::printf("gtav_adaptive_rule_test: %s\n", g_bad ? "FAIL" : "PASS");
  return g_bad ? 1 : 0;
}
