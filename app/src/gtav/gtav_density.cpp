#include "gtav_density.h"

#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/hook.h>

#include <atomic>
#include <chrono>

REXCVAR_DEFINE_INT32(gtav_density, 50, "GTAV",
                     "Pedestrians and cars on the streets, in percent of the game's own number (50, 80 or 100). Below "
                     "100 the game's this-frame density multipliers are set every frame; a script's lower value wins")
    .range(10, 100);

REXCVAR_DEFINE_INT32(gtav_ambient_traffic, -1, "GTAV",
                     "Random trains, boats, garbage trucks and low-priority parked cars (SET_RANDOM_TRAINS, "
                     "SET_RANDOM_BOATS, SET_GARBAGE_TRUCKS, SET_ALL_LOW_PRIORITY_VEHICLE_GENERATORS_ACTIVE): -1 off at "
                     "50 % density and below (the release preset) and on above, 0 off, 1 on as the game. Off is set "
                     "again every 2 s (a script may turn them back on). A/B 264: its off half has them on")
    .range(-1, 1);

REX_EXTERN(sub_82CE6270);
REX_EXTERN(sub_82CE6280);
REX_EXTERN(sub_82D315C0);
REX_EXTERN(sub_82D315F8);
REX_EXTERN(sub_82D31618);
REX_EXTERN(sub_82D31768);
REX_EXTERN(sub_82D318F8);
REX_EXTERN(sub_82D31918);
REX_EXTERN(sub_82D314C8);

namespace banjo::renut_gpu {
extern std::atomic<int> g_ab_off;
}

namespace gtav {

void ApplyDensity(PPCContext& ctx, uint8_t* base) {
  const int32_t percent = REXCVAR_GET(gtav_density);
  static int32_t logged = 100;
  if (percent != logged) {
    logged = percent;
    REXLOG_INFO("[density] pedestrians and cars at {} %", percent);
  }
  if (percent >= 100) return;
  const uint32_t d = script::F(float(percent) / 100.0f);
  script::Call(ctx, base, sub_82CE6270, {d});
  script::Call(ctx, base, sub_82CE6280, {d, d});
  script::Call(ctx, base, sub_82D315C0, {d});
  script::Call(ctx, base, sub_82D315F8, {d});
  script::Call(ctx, base, sub_82D31618, {d});
}

void ApplyAmbientTraffic(PPCContext& ctx, uint8_t* base) {
  const int32_t key = REXCVAR_GET(gtav_ambient_traffic);
  const bool wanted = key < 0 ? REXCVAR_GET(gtav_density) > 50 : key != 0;
  const bool on = wanted || banjo::renut_gpu::g_ab_off.load(std::memory_order_relaxed) == 264;
  static int applied = -1;
  static std::chrono::steady_clock::time_point next{};
  const auto now = std::chrono::steady_clock::now();
  if (on && applied != 0)
    return;
  if (!on && applied == 0 && now < next)
    return;
  const uint32_t value = on ? 1u : 0u;
  script::Call(ctx, base, sub_82D31768, {value});
  script::Call(ctx, base, sub_82D318F8, {value});
  script::Call(ctx, base, sub_82D31918, {value});
  script::Call(ctx, base, sub_82D314C8, {value});
  if (applied != int(value))
    REXLOG_INFO("[traffic] random trains, boats, garbage trucks and low-priority parked cars {} (gtav_ambient_traffic)",
                on ? "on" : "off");
  applied = int(value);
  next = now + std::chrono::seconds(2);
}

}  // namespace gtav
