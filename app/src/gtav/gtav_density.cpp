#include "gtav_density.h"

#include "gtav_cutscene.h"
#include "gtav_ground_distance.h"
#include "gtav_script_call.h"
#include "gtav_work_budgets.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/hook.h>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <utility>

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
                      "Not during a cutscene. A script of the game that sets a scale of its own gets exactly that; once it "
                      "stops, the scale goes back to this one over 10 s, as the game's own");

REXCVAR_DEFINE_DOUBLE(gtav_shadow_cascade_scale, 1.0, "GTAV",
                      "Sun shadow reach: CASCADE_SHADOWS_SET_CASCADE_BOUNDS_SCALE every frame with this scale (1 = as "
                      "the game, off); set back to 1 for a cutscene");

REXCVAR_DEFINE_BOOL(gtav_scope_full_distance, true, "GTAV",
                    "With gtav_lod_scale below 1: through a first-person weapon scope (IS_FIRST_PERSON_AIM_CAM_ACTIVE, "
                    "the sniper rifles), the phone's camera and any camera zoomed in to 28 degrees or less the scale is "
                    "not overridden, and the game stretches the distance by the zoom of the same frame's camera, as with "
                    "the full draw distance. Its 10 s blend back after an override is called off. Aiming over the "
                    "shoulder, 35 degrees at the narrowest, stays reduced. Shadows stay as they are");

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

using Clock = std::chrono::steady_clock;

constexpr uint32_t kDistance = 0x83B4u << 16 | 0xF650u;
constexpr uint32_t kAskedScale = kDistance + 12, kScale = kDistance + 48, kDistanceFlags = kDistance + 84;
constexpr uint32_t kLastAskedScale = kDistance + 88, kBlendPassed = kDistance + 92;
constexpr uint32_t kAsked = 0x80000000, kBlendBack = 0x40000000, kAskedLastFrame = 0x20000000;
constexpr uint32_t kCameraFov = (0x838Eu << 16 | 0x3140u) + 96;
constexpr float kZoomStartFov = 33.0f, kZoomFullFov = 28.0f, kUnzoomedTangent = 0.41421357f;
constexpr float kBlendSeconds = 10.0f, kHalfDegree = 0.0087266463f;
constexpr auto kScriptPause = std::chrono::milliseconds(250);

enum class Keeper { kKey, kGame, kScript };

struct Turn {
  Keeper keeper = Keeper::kKey;
  uint32_t ours = 0;
  float left_at = 0.0f;
  Clock::time_point script_until{}, left{};
};

Turn g_turn;

float LoadFloat(const uint8_t* base, uint32_t a) { return std::bit_cast<float>(script::Load32(base, a)); }

bool ScopeActive(PPCContext& ctx, uint8_t* base) { return script::Call(ctx, base, sub_82C770B0, {}) & 0xFF; }

bool ScriptAsks(const uint8_t* base) {
  const uint32_t flags = script::Load32(base, kDistanceFlags);
  if (flags & kAsked) return script::Load32(base, kAskedScale) != g_turn.ours;
  return flags & kAskedLastFrame && script::Load32(base, kLastAskedScale) != g_turn.ours;
}

void LeaveDistanceToGame(uint8_t* base) {
  if (script::Load32(base, kLastAskedScale) != g_turn.ours) return;
  script::Store32(base, kDistanceFlags, script::Load32(base, kDistanceFlags) & ~kBlendBack);
}

float ZoomShare(float fov) { return std::clamp((kZoomStartFov - fov) / (kZoomStartFov - kZoomFullFov), 0.0f, 1.0f); }

float Zoomed(float lod, float fov) {
  const float share = ZoomShare(fov);
  return share > 0.0f ? lod + (kUnzoomedTangent / std::tan(fov * kHalfDegree) - lod) * share : lod;
}

float AfterScript(float lod, Clock::time_point now) {
  const float passed = std::chrono::duration<float>(now - g_turn.left).count() / kBlendSeconds;
  return passed < 1.0f ? g_turn.left_at + (lod - g_turn.left_at) * passed : lod;
}

Keeper ChooseKeeper(PPCContext& ctx, uint8_t* base, float lod, Clock::time_point now) {
  if (ScriptAsks(base)) g_turn.script_until = now + kScriptPause;
  if (now < g_turn.script_until) return Keeper::kScript;
  if (lod > 1.0f || !REXCVAR_GET(gtav_scope_full_distance)) return Keeper::kKey;
  return ScopeActive(ctx, base) || ZoomShare(LoadFloat(base, kCameraFov)) >= 1.0f ? Keeper::kGame : Keeper::kKey;
}

void NoteKeeper(const uint8_t* base, Keeper keeper, Clock::time_point now) {
  const Keeper before = std::exchange(g_turn.keeper, keeper);
  if (keeper == before) return;
  g_turn.left = before == Keeper::kScript ? now : Clock::time_point{};
  g_turn.left_at = LoadFloat(base, kScale);
  REXLOG_INFO("[draw-distance] {}", keeper == Keeper::kScript ? "a script's own distance"
                                    : keeper == Keeper::kGame ? "zoomed in: the game's own distance"
                                                              : "reduced again");
}

float OurScale(PPCContext& ctx, uint8_t* base, float lod) {
  const auto now = Clock::now();
  NoteKeeper(base, ChooseKeeper(ctx, base, lod, now), now);
  if (g_turn.keeper == Keeper::kGame) LeaveDistanceToGame(base);
  if (g_turn.keeper != Keeper::kKey) return 1.0f;
  if (script::Load32(base, kDistanceFlags) & kAsked) return std::bit_cast<float>(g_turn.ours);
  const bool zoom = lod < 1.0f && REXCVAR_GET(gtav_scope_full_distance);
  const float scale = AfterScript(zoom ? Zoomed(lod, LoadFloat(base, kCameraFov)) : lod, now);
  g_turn.ours = script::F(scale);
  script::Store32(base, kBlendPassed, 0);
  return scale;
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
  const float reduced = std::min(1.0f, lod);
  if (lod != 1.0f) lod = OurScale(ctx, base, lod);
  KeepGroundDistance(base, std::min(1.0f, float(REXCVAR_GET(gtav_lod_scale))),
                     g_turn.keeper == Keeper::kKey ? reduced : 1.0f);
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
