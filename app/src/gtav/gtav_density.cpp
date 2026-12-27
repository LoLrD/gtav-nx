#include "gtav_density.h"

#include "gtav_cutscene.h"
#include "gtav_ground_distance.h"
#include "gtav_script_call.h"
#include "gtav_work_budgets.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/hook.h>

#include <algorithm>
#include <chrono>

REXCVAR_DEFINE_INT32(gtav_density, 50, "GTAV",
                     "Pedestrians and cars on the streets, in percent of the game's own number (50, 80 or 100). Below "
                     "100 the game's this-frame density multipliers are set every frame; a script's lower value wins")
    .range(10, 100);

REXCVAR_DEFINE_INT32(gtav_ambient_traffic, -1, "GTAV",
                     "Random trains, boats, garbage trucks and low-priority parked cars (SET_RANDOM_TRAINS, "
                     "SET_RANDOM_BOATS, SET_GARBAGE_TRUCKS, SET_ALL_LOW_PRIORITY_VEHICLE_GENERATORS_ACTIVE): -1 off at "
                     "50 % density and below (the release preset) and on above, 0 off, 1 on as the game. Off is set "
                     "again every 2 s (a script may turn them back on)")
    .range(-1, 1);

REXCVAR_DEFINE_DOUBLE(gtav_lod_scale, 1.0, "GTAV",
                      "Draw distance: OVERRIDE_LODSCALE_THIS_FRAME every frame with this scale (1 = as the game, off). "
                      "Not during a cutscene");

REXCVAR_DEFINE_DOUBLE(gtav_shadow_cascade_scale, 1.0, "GTAV",
                      "Sun shadow reach: CASCADE_SHADOWS_SET_CASCADE_BOUNDS_SCALE every frame with this scale (1 = as "
                      "the game, off); set back to 1 for a cutscene");

REXCVAR_DEFINE_BOOL(gtav_scope_full_distance, true, "GTAV",
                    "With gtav_lod_scale below 1: through a first-person weapon scope (IS_FIRST_PERSON_AIM_CAM_ACTIVE, "
                    "the sniper rifles) the scale is not overridden, and the game stretches the distance by the zoom of "
                    "the same frame's camera, as with the full draw distance. Its 10 s blend back after an override is "
                    "called off. Shadows stay as they are");

REXCVAR_DEFINE_BOOL(gtav_shadow_sun_waits, false, "GTAV",
                    "CASCADE_SHADOWS_ENABLE_FREEZER once at the start: the sun of the shadow maps stands while the "
                    "camera and the player stand and catches up with the clock as they move. The game's scripts turn it "
                    "on only after a time lapse, so from a loaded game until the first one the shadows crept over walls "
                    "in jumps with nothing else moving. The scripts still turn it off and on themselves. false: as the "
                    "scripts leave it");

REX_EXTERN(sub_82CE6270);
REX_EXTERN(sub_82CE6280);
REX_EXTERN(sub_82D315C0);
REX_EXTERN(sub_82D315F8);
REX_EXTERN(sub_82D31618);
REX_EXTERN(sub_82D31768);
REX_EXTERN(sub_82D318F8);
REX_EXTERN(sub_82D31918);
REX_EXTERN(sub_82D314C8);
REX_EXTERN(sub_82CF1528);
REX_EXTERN(sub_82C7D360);
REX_EXTERN(sub_82C7D3F8);
REX_EXTERN(sub_82C770B0);

namespace gtav {

namespace {

constexpr uint32_t kDistanceFlags = (0x83B4u << 16 | 0xF650u) + 84, kBlendBack = 0x40000000;

bool ScopeActive(PPCContext& ctx, uint8_t* base) { return script::Call(ctx, base, sub_82C770B0, {}) & 0xFF; }

void LeaveDistanceToGame(uint8_t* base) {
  script::Store32(base, kDistanceFlags, script::Load32(base, kDistanceFlags) & ~kBlendBack);
}

}  // namespace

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
  const bool on = key < 0 ? REXCVAR_GET(gtav_density) > 50 : key != 0;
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

void ApplyDrawDistance(PPCContext& ctx, uint8_t* base) {
  static float applied_cascade = 1.0f, logged_lod = 1.0f;
  static bool logged_scope = false;
  float lod = float(REXCVAR_GET(gtav_lod_scale));
  float cascade = float(REXCVAR_GET(gtav_shadow_cascade_scale));
  if (lod == 1.0f && cascade == 1.0f && applied_cascade == 1.0f && logged_lod == 1.0f) return;
  if (CutscenePlaying(base)) {
    lod = 1.0f;
    cascade = 1.0f;
  }
  if (lod != logged_lod || cascade != applied_cascade)
    REXLOG_INFO("[draw-distance] LOD scale {}, cascade bounds scale {}", lod, cascade);
  logged_lod = lod;
  NoteDrawDistance(lod < 1.0f);
  const bool scope = lod < 1.0f && REXCVAR_GET(gtav_scope_full_distance) && ScopeActive(ctx, base);
  if (scope) lod = 1.0f;
  if (scope != logged_scope)
    REXLOG_INFO("[draw-distance] {}", scope ? "scope on: the game's own distance" : "scope off: reduced again");
  logged_scope = scope;
  KeepGroundDistance(base, std::min(1.0f, float(REXCVAR_GET(gtav_lod_scale))), std::min(1.0f, lod));
  if (scope) LeaveDistanceToGame(base);
  if (lod != 1.0f) script::Call(ctx, base, sub_82CF1528, {script::F(lod)});
  if (cascade != 1.0f || applied_cascade != 1.0f) script::Call(ctx, base, sub_82C7D360, {script::F(cascade)});
  applied_cascade = cascade;
}

void HoldShadowSun(PPCContext& ctx, uint8_t* base) {
  static bool held = false;
  if (held || !REXCVAR_GET(gtav_shadow_sun_waits)) return;
  held = true;
  script::Call(ctx, base, sub_82C7D3F8, {1u});
}

}  // namespace gtav
