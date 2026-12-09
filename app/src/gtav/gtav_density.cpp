#include "gtav_density.h"

#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/hook.h>

REXCVAR_DEFINE_INT32(gtav_density, 50, "GTAV",
                     "Pedestrians and cars on the streets, in percent of the game's own number (50, 80 or 100). Below "
                     "100 the game's this-frame density multipliers are set every frame; a script's lower value wins")
    .range(10, 100);

REX_EXTERN(sub_82CE6270);
REX_EXTERN(sub_82CE6280);
REX_EXTERN(sub_82D315C0);
REX_EXTERN(sub_82D315F8);
REX_EXTERN(sub_82D31618);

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

}  // namespace gtav
