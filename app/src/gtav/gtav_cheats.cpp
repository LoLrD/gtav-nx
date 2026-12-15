#include "gtav_cheats.h"

#include "gtav_script_call.h"

#include <rex/logging.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <sstream>
#include <string_view>

REX_EXTERN(sub_824F5DF8);
REX_EXTERN(sub_82C6DB48);
REX_EXTERN(sub_82C76970);
REX_EXTERN(sub_82C77D10);
REX_EXTERN(sub_82C77D60);
REX_EXTERN(sub_82C80038);
REX_EXTERN(sub_82C80458);
REX_EXTERN(sub_82C808C8);
REX_EXTERN(sub_82C816E0);
REX_EXTERN(sub_82C81768);
REX_EXTERN(sub_82C81A20);
REX_EXTERN(sub_82C824D8);
REX_EXTERN(sub_82C87798);
REX_EXTERN(sub_82C88C78);
REX_EXTERN(sub_82C9ADD8);
REX_EXTERN(sub_82C9AF18);
REX_EXTERN(sub_82C9BE78);
REX_EXTERN(sub_82C9C000);
REX_EXTERN(sub_82C9C068);
REX_EXTERN(sub_82CD6E70);
REX_EXTERN(sub_82CE8B18);
REX_EXTERN(sub_82CE8C10);
REX_EXTERN(sub_82CE8CD0);
REX_EXTERN(sub_82CE9818);
REX_EXTERN(sub_82CE9A20);
REX_EXTERN(sub_82CEA030);
REX_EXTERN(sub_82CF0A90);
REX_EXTERN(sub_82CF0AE0);
REX_EXTERN(sub_82CF0B50);
REX_EXTERN(sub_82CF0CC0);
REX_EXTERN(sub_82CF0D10);
REX_EXTERN(sub_82CF1220);
REX_EXTERN(sub_82D0BF30);
REX_EXTERN(sub_82D0BF80);
REX_EXTERN(sub_82D0C350);
REX_EXTERN(sub_82D0C3D8);
REX_EXTERN(sub_82D0C510);
REX_EXTERN(sub_82D19448);
REX_EXTERN(sub_82D197D0);
REX_EXTERN(sub_82D1FEC8);
REX_EXTERN(sub_82D4E168);
REX_EXTERN(sub_82D4FCB8);
REX_EXTERN(sub_82D503C8);
REX_EXTERN(sub_82D503D8);
REX_EXTERN(sub_82D50A58);
REX_EXTERN(sub_82D575D0);
REX_EXTERN(sub_82D575F0);
REX_EXTERN(sub_82D5CBC8);

namespace gtav::cheats {

uint32_t GlobalAddress(uint32_t index);

namespace {

using gtav::script::Call;
using gtav::script::F;
using gtav::script::Joaat;
using gtav::script::Load32;
using gtav::script::Store32;
using Clock = std::chrono::steady_clock;

constexpr auto kClearWeatherTypePersist = sub_82C6DB48;
constexpr auto kSetGameplayCamRelativeHeading = sub_82C76970;
constexpr auto kSetClockTime = sub_82C77D10;
constexpr auto kPauseClock = sub_82C77D60;
constexpr auto kBeginTextCommandThefeedPost = sub_82C80038;
constexpr auto kEndTextCommandThefeedPostTicker = sub_82C80458;
constexpr auto kAddTextComponentSubstringTextLabel = sub_82C808C8;
constexpr auto kGetWaypointBlipEnumId = sub_82C816E0;
constexpr auto kGetFirstBlipInfoId = sub_82C81768;
constexpr auto kGetBlipInfoIdCoord = sub_82C81A20;
constexpr auto kDoesBlipExist = sub_82C824D8;
constexpr auto kGetGroundZFor3dCoord = sub_82C87798;
constexpr auto kHasCheatWithHashBeenActivated = sub_82C88C78;
constexpr auto kGetEntityCoords = sub_82C9ADD8;
constexpr auto kGetEntityHeading = sub_82C9AF18;
constexpr auto kSetVehicleAsNoLongerNeeded = sub_82C9BE78;
constexpr auto kSetEntityCoordsNoOffset = sub_82C9C000;
constexpr auto kSetEntityHeading = sub_82C9C068;
constexpr auto kStatSetCheatIsActive = sub_82CD6E70;
constexpr auto kClearPlayerWantedLevel = sub_82CE8B18;
constexpr auto kGetPlayerWantedLevel = sub_82CE8C10;
constexpr auto kIsPlayerPlaying = sub_82CE8CD0;
constexpr auto kIsPlayerControlOn = sub_82CE9818;
constexpr auto kPlayerId = sub_82CE9A20;
constexpr auto kSetPlayerInvincible = sub_82CEA030;
constexpr auto kHasModelLoaded = sub_82CF0A90;
constexpr auto kSetModelAsNoLongerNeeded = sub_82CF0AE0;
constexpr auto kIsModelInCdimage = sub_82CF0B50;
constexpr auto kRequestModel = sub_82CF0CC0;
constexpr auto kRequestCollisionAtCoord = sub_82CF0D10;
constexpr auto kIsPlayerSwitchInProgress = sub_82CF1220;
constexpr auto kIsPedInAnyVehicle = sub_82D0BF30;
constexpr auto kIsPedInjured = sub_82D0BF80;
constexpr auto kIsPedModel = sub_82D0C350;
constexpr auto kSetPedIntoVehicle = sub_82D0C3D8;
constexpr auto kGetVehiclePedIsIn = sub_82D0C510;
constexpr auto kStatSetInt = sub_82D19448;
constexpr auto kStatGetInt = sub_82D197D0;
constexpr auto kGetNumberOfThreadsRunningTheScriptWithThisHash = sub_82D1FEC8;
constexpr auto kSetVehicleOnGroundProperly = sub_82D4E168;
constexpr auto kSetVehicleDirtLevel = sub_82D4FCB8;
constexpr auto kSetVehicleFixed = sub_82D503C8;
constexpr auto kSetVehicleDeformationFixed = sub_82D503D8;
constexpr auto kSetVehicleEngineHealth = sub_82D50A58;
constexpr auto kSetPedInfiniteAmmoClip = sub_82D575D0;
constexpr auto kGiveDelayedWeaponToPed = sub_82D575F0;
constexpr auto kCreateVehicle = sub_82D5CBC8;

constexpr uint32_t kScriptGlobals = 0x83DDD930;
constexpr uint32_t kCheatBlocks = 20179;
constexpr uint32_t kMissionType = 30322;
constexpr uint32_t kCheatsOff = 79808;
constexpr uint32_t kGameState = 81551;
constexpr uint32_t kPhoneState = 10435;
constexpr uint32_t kMissionDenied = 94706;
constexpr int kAllCheats = 23;
constexpr int kPlayerCheats = 21;
constexpr int kWorldCheats = 22;
constexpr uint32_t kCodeKeys = 0x83A6D250;
constexpr size_t kCodeLength = 19;
constexpr float kRadians = 0.0174532925f;

struct Code {
  std::string_view name, buttons;
};

constexpr Code kCodes[] = {
    {"INVINCIBILITY", "RIGHT A RIGHT LEFT RIGHT RB RIGHT LEFT A Y"},
    {"HEALTH_ARMOR", "B LB Y RT A X B RIGHT X LB LB LB"},
    {"WEAPONS", "Y RT LEFT LB A RIGHT Y DOWN X LB LB LB"},
    {"ABILITY", "A A X RB LB A RIGHT LEFT A"},
    {"WANTED_DOWN", "RB RB B RT RIGHT LEFT RIGHT LEFT RIGHT LEFT"},
    {"WANTED_UP", "RB RB B RT LEFT RIGHT LEFT RIGHT LEFT RIGHT"},
    {"WEATHER", "RT A LB LB LT LT LT X"},
    {"SLOWMO", "Y LEFT RIGHT RIGHT X RT RB"},
    {"SLOWMO_AIM", "X LT RB Y LEFT X LT RIGHT A"},
    {"EXPLOSIVE_AMMO", "RIGHT X A LEFT RB RT LEFT RIGHT RIGHT LB LB LB"},
    {"FLAMING_BULLETS", "LB RB X RB LEFT RT RB LEFT X RIGHT LB LB"},
    {"EXPLOSIVE_MELEE", "RIGHT LEFT A Y RB B B B LT"},
    {"SUPER_JUMP", "LEFT LEFT Y Y RIGHT RIGHT LEFT RIGHT X RB RT"},
    {"FAST_RUN", "Y LEFT RIGHT RIGHT LT LB X"},
    {"FAST_SWIM", "LEFT LEFT LB RIGHT RIGHT RT LEFT LT RIGHT"},
    {"SKYFALL", "LB LT RB RT LEFT RIGHT LEFT RIGHT LB LT RB RT LEFT RIGHT LEFT RIGHT"},
    {"DRUNK", "Y RIGHT RIGHT LEFT RIGHT X B LEFT"},
    {"MOON_GRAVITY", "LEFT LEFT LB RB LB RIGHT LEFT LB LEFT"},
    {"SLIDEY_CARS", "Y RB RB LEFT RB LB RT LB"},
    {"PARACHUTE", "LEFT RIGHT LB LT RB RT RT LEFT LEFT RIGHT LB"},
    {"BUZZARD", "B B LB B B B LB LT RB Y B Y"},
    {"COMET", "RB B RT RIGHT LB LT A A X RB"},
    {"SANCHEZ", "B A LB B B LB B RB RT LT LB LB"},
    {"TRASHMASTER", "B RB B RB LEFT LEFT RB LB B RIGHT"},
    {"LIMO", "RT RIGHT LT LEFT LEFT RB LB B RIGHT"},
    {"STUNT_PLANE", "B RIGHT LB LT LEFT RB LB LB LEFT LEFT A Y"},
    {"CADDY", "B LB LEFT RB LT A RB LB B A"},
    {"RAPID_GT", "RT LB B RIGHT LB RB RIGHT LEFT B RT"},
    {"DUSTER", "RIGHT LEFT RB RB RB LEFT Y Y A B LB LB"},
    {"PCJ600", "RB RIGHT LEFT RIGHT RT LEFT RIGHT X RIGHT LT LB LB"},
    {"BMX", "LEFT LEFT RIGHT RIGHT LEFT RIGHT X B Y RB RT"},
};

constexpr float kProbeHeights[] = {100, 150, 50, 0, 200, 250, 300, 350, 400, 450, 500, 550, 600, 650, 700, 750, 800};

struct Waypoint {
  bool active = false;
  bool probing = false;
  float x = 0.0f, y = 0.0f;
  size_t step = 0;
  Clock::time_point next{};
};

struct CodeCheck {
  std::string name;
  Clock::time_point at{};
};

struct PendingVehicle {
  uint32_t model = 0;
  Clock::time_point until{};
};

enum class Rule { kTeleport, kInvincible, kAmmo, kWanted, kVehicle, kRepair, kMoney, kWorld };

struct Toggle {
  std::atomic<bool> on{false};
};

Waypoint g_waypoint;
CodeCheck g_code_check;
PendingVehicle g_vehicle;
Toggle g_god;
Toggle g_ammo;
Toggle g_never_wanted;
Toggle g_freeze;

char Letter(std::string_view button) {
  if (button == "UP") return 'U';
  if (button == "DOWN") return 'D';
  if (button == "LEFT") return 'L';
  if (button == "RIGHT") return 'R';
  if (button == "LB") return '1';
  if (button == "LT") return '2';
  if (button == "RB") return '3';
  if (button == "RT") return '4';
  return button[0];
}

std::string Letters(std::string_view buttons) {
  std::istringstream in{std::string(buttons)};
  std::string letters;
  for (std::string button; in >> button;) letters += Letter(button);
  return letters;
}

uint32_t Scratch(const PPCContext& ctx) { return ((ctx.r1.u32 - 512) & ~15u) + 384; }

float LoadF(const uint8_t* base, uint32_t a) { return std::bit_cast<float>(Load32(base, a)); }

bool Flag(std::istringstream& in) {
  int value = 0;
  in >> value;
  return value != 0;
}

void MarkCheat(PPCContext& ctx, uint8_t* base) { Call(ctx, base, kStatSetCheatIsActive, {}); }

uint32_t Guest32(uint32_t address) {
  const auto* p = rex::system::kernel_memory()->TranslateVirtual<const uint8_t*>(address);
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

int32_t Global(uint32_t index) { return int32_t(Guest32(GlobalAddress(index))); }

bool ScriptRunning(PPCContext& ctx, uint8_t* base, std::string_view name) {
  return Call(ctx, base, kGetNumberOfThreadsRunningTheScriptWithThisHash, {Joaat(name)}) > 0;
}

bool EnteringBlocked(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  const uint32_t player = Call(ctx, base, kPlayerId, {});
  const int32_t state = Global(kGameState);
  return (Call(ctx, base, kIsPedInjured, {ped}) & 0xFF) || !(Call(ctx, base, kIsPlayerPlaying, {player}) & 0xFF) ||
         !(Call(ctx, base, kIsPlayerControlOn, {player}) & 0xFF) ||
         (Call(ctx, base, kIsPlayerSwitchInProgress, {}) & 0xFF) || state < 10 || state > 13;
}

const char* Denial(PPCContext& ctx, uint8_t* base, uint32_t ped, Rule rule, bool entering) {
  if (Global(kCheatsOff) == 1 || (entering && EnteringBlocked(ctx, base, ped))) return "CHEAT_NOT_NOW";
  const int32_t blocks = Global(kCheatBlocks);
  const auto blocked = [&](int group, int bit) {
    return ((blocks >> kAllCheats) | (blocks >> group) | (blocks >> bit)) & 1;
  };
  const int32_t type = Global(kMissionType);
  const bool mission = type == 0 || type == 2 || type == 3 || type == 4 || type == 8 || type == 9 || type == 10 ||
                       Global(kMissionDenied) != 0;
  const bool phone = entering && (ScriptRunning(ctx, base, "cellphone_flashhand") || Global(kPhoneState) > 3);
  const auto player_rule = [&](int bit) -> const char* {
    if (mission) return "CHEAT_MISSION_DENIED";
    if (phone) return "CHEAT_PHONE_DENIED";
    return bit >= 0 && blocked(kPlayerCheats, bit) ? "CHEAT_NOT_NOW" : nullptr;
  };
  const auto world_rule = [&](int bit, bool also) -> const char* {
    if (blocked(kWorldCheats, bit) || also) return "CHEAT_NOT_NOW";
    return phone ? "CHEAT_PHONE_DENIED" : nullptr;
  };
  switch (rule) {
    case Rule::kTeleport:
      return player_rule(17);
    case Rule::kInvincible:
      return player_rule(15);
    case Rule::kMoney:
      return (blocks >> kAllCheats) & 1 ? "CHEAT_NOT_NOW" : player_rule(-1);
    case Rule::kAmmo:
      return world_rule(4, false);
    case Rule::kWanted:
      return world_rule(9, false);
    case Rule::kWorld:
      return world_rule(5, false);
    case Rule::kRepair:
      return world_rule(6, type == 8 || type == 9);
    case Rule::kVehicle:
      return world_rule(20, type == 8 || ScriptRunning(ctx, base, "barry1") || ScriptRunning(ctx, base, "tennis"));
  }
  return nullptr;
}

uint32_t Text(const PPCContext& ctx, uint8_t* base, uint32_t offset, std::string_view text) {
  const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + offset;
  std::memcpy(base + at, text.data(), text.size());
  base[at + text.size()] = 0;
  return at;
}

void Notify(PPCContext& ctx, uint8_t* base, const char* label) {
  Call(ctx, base, kBeginTextCommandThefeedPost, {Text(ctx, base, 400, "CHEAT_DENIED")});
  Call(ctx, base, kAddTextComponentSubstringTextLabel, {Text(ctx, base, 448, label)});
  Call(ctx, base, kEndTextCommandThefeedPostTicker, {0, 1});
}

bool RuleOf(const std::string& cmd, bool turning_on, Rule& rule) {
  if (cmd == "waypoint" || cmd == "go") rule = Rule::kTeleport;
  else if (cmd == "god" && turning_on) rule = Rule::kInvincible;
  else if (cmd == "ammo" && turning_on) rule = Rule::kAmmo;
  else if (cmd == "wanted" || (cmd == "neverwanted" && turning_on)) rule = Rule::kWanted;
  else if (cmd == "spawn" || cmd == "car") rule = Rule::kVehicle;
  else if (cmd == "repair") rule = Rule::kRepair;
  else if (cmd == "money") rule = Rule::kMoney;
  else if (cmd == "weather" || cmd == "weathergame" || cmd == "hour" || (cmd == "freezetime" && turning_on))
    rule = Rule::kWorld;
  else return false;
  return true;
}

std::string TypeCode(PPCContext& ctx, uint8_t* base, const std::string& name) {
  const auto code = std::find_if(std::begin(kCodes), std::end(kCodes), [&](const Code& c) { return c.name == name; });
  if (code == std::end(kCodes)) {
    REXLOG_WARN("[cheats] unknown code {}", name);
    return {};
  }
  const std::string letters = Letters(code->buttons);
  std::memset(base + kCodeKeys, 0, kCodeLength + 1);
  std::memcpy(base + kCodeKeys + kCodeLength - letters.size(), letters.data(), letters.size());
  const PPCContext saved = ctx;
  ctx.r1.u32 = (ctx.r1.u32 - 512) & ~15u;
  sub_824F5DF8(ctx, base);
  ctx = saved;
  g_code_check = {name, Clock::now() + std::chrono::milliseconds(1500)};
  REXLOG_INFO("[cheats] code {}: {} ({:08X})", name, letters, Joaat(letters));
  return letters;
}

void TickCodeCheck(const uint8_t* base, Clock::time_point now) {
  if (g_code_check.name.empty() || now < g_code_check.at) return;
  const bool taken = std::all_of(base + kCodeKeys, base + kCodeKeys + kCodeLength + 1, [](uint8_t c) { return !c; });
  REXLOG_INFO("[cheats] code {}: {}", g_code_check.name, taken ? "taken by the game" : "not taken by the game here");
  g_code_check.name.clear();
}

uint32_t PlayerEntity(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  if (Call(ctx, base, kIsPedInAnyVehicle, {ped, 0}) & 0xFF) return Call(ctx, base, kGetVehiclePedIsIn, {ped, 0});
  return ped;
}

void Place(PPCContext& ctx, uint8_t* base, uint32_t entity, float x, float y, float z) {
  Call(ctx, base, kRequestCollisionAtCoord, {F(x), F(y), F(z)});
  Call(ctx, base, kSetEntityCoordsNoOffset, {entity, F(x), F(y), F(z), 0, 0, 0});
}

void StartWaypoint(PPCContext& ctx, uint8_t* base) {
  const uint32_t blip = Call(ctx, base, kGetFirstBlipInfoId, {Call(ctx, base, kGetWaypointBlipEnumId, {})});
  if (!blip || !(Call(ctx, base, kDoesBlipExist, {blip}) & 0xFF)) {
    REXLOG_INFO("[cheats] waypoint: no marker on the map");
    return;
  }
  uint32_t xyz[3];
  Call(ctx, base, kGetBlipInfoIdCoord, {blip}, xyz);
  g_waypoint = {true, false, std::bit_cast<float>(xyz[0]), std::bit_cast<float>(xyz[1]), 0, {}};
  REXLOG_INFO("[cheats] waypoint: marker at {:.1f} {:.1f}", g_waypoint.x, g_waypoint.y);
}

void TickWaypoint(PPCContext& ctx, uint8_t* base, uint32_t ped, Clock::time_point now) {
  Waypoint& w = g_waypoint;
  if (!w.active || now < w.next) return;
  if (EnteringBlocked(ctx, base, ped)) {
    w.active = false;
    REXLOG_INFO("[cheats] waypoint: stopped, the player can no longer be moved");
    return;
  }
  const uint32_t entity = PlayerEntity(ctx, base, ped);
  if (w.probing) {
    const uint32_t out = Scratch(ctx);
    Store32(base, out, 0);
    if (Call(ctx, base, kGetGroundZFor3dCoord, {F(w.x), F(w.y), F(kProbeHeights[w.step]), out}) & 0xFF) {
      const float z = LoadF(base, out) + 1.0f;
      Place(ctx, base, entity, w.x, w.y, z);
      REXLOG_INFO("[cheats] waypoint: at {:.1f} {:.1f} {:.1f} (probe {})", w.x, w.y, z, w.step);
      w.active = false;
      return;
    }
    w.probing = false;
    if (++w.step == std::size(kProbeHeights)) {
      Place(ctx, base, entity, w.x, w.y, 1000.0f);
      Call(ctx, base, kGiveDelayedWeaponToPed, {ped, Joaat("GADGET_PARACHUTE"), 1, 1});
      REXLOG_INFO("[cheats] waypoint: no ground found, dropped with a parachute");
      w.active = false;
      return;
    }
  }
  Place(ctx, base, entity, w.x, w.y, kProbeHeights[w.step]);
  w.probing = true;
  w.next = now + std::chrono::milliseconds(150);
}

void RequestVehicle(PPCContext& ctx, uint8_t* base, const std::string& name) {
  const uint32_t model = Joaat(name);
  if (!(Call(ctx, base, kIsModelInCdimage, {model}) & 0xFF)) {
    REXLOG_WARN("[cheats] vehicle {}: not in the game's data", name);
    return;
  }
  g_vehicle = {model, Clock::now() + std::chrono::seconds(15)};
  Call(ctx, base, kRequestModel, {model});
  REXLOG_INFO("[cheats] vehicle {}: requested", name);
}

void TickVehicle(PPCContext& ctx, uint8_t* base, uint32_t ped, Clock::time_point now) {
  if (!g_vehicle.model) return;
  if (!(Call(ctx, base, kHasModelLoaded, {g_vehicle.model}) & 0xFF)) {
    if (now < g_vehicle.until) {
      Call(ctx, base, kRequestModel, {g_vehicle.model});
      return;
    }
    REXLOG_WARN("[cheats] vehicle: model not loaded");
    g_vehicle.model = 0;
    return;
  }
  uint32_t xyz[3];
  Call(ctx, base, kGetEntityCoords, {ped, 1}, xyz);
  const uint32_t heading = Call(ctx, base, kGetEntityHeading, {ped});
  float x = std::bit_cast<float>(xyz[0]), y = std::bit_cast<float>(xyz[1]);
  if (Call(ctx, base, kIsPedInAnyVehicle, {ped, 0}) & 0xFF) {
    const float h = std::bit_cast<float>(heading) * kRadians;
    x -= std::sin(h) * 8.0f;
    y += std::cos(h) * 8.0f;
  }
  const uint32_t vehicle = Call(ctx, base, kCreateVehicle,
                                {g_vehicle.model, F(x), F(y), F(std::bit_cast<float>(xyz[2]) + 0.5f), heading, 1, 1});
  if (vehicle) {
    Call(ctx, base, kSetVehicleOnGroundProperly, {vehicle});
    Call(ctx, base, kSetPedIntoVehicle, {ped, vehicle, uint32_t(-1)});
    const uint32_t handle = Scratch(ctx);
    Store32(base, handle, vehicle);
    Call(ctx, base, kSetVehicleAsNoLongerNeeded, {handle});
  }
  Call(ctx, base, kSetModelAsNoLongerNeeded, {g_vehicle.model});
  REXLOG_INFO("[controls] vehicle {:08X}", vehicle);
  g_vehicle.model = 0;
}

void Repair(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  if (!(Call(ctx, base, kIsPedInAnyVehicle, {ped, 0}) & 0xFF)) {
    REXLOG_INFO("[cheats] repair: not in a vehicle");
    return;
  }
  const uint32_t vehicle = Call(ctx, base, kGetVehiclePedIsIn, {ped, 0});
  Call(ctx, base, kSetVehicleFixed, {vehicle});
  Call(ctx, base, kSetVehicleDeformationFixed, {vehicle});
  Call(ctx, base, kSetVehicleDirtLevel, {vehicle, F(0.0f)});
  Call(ctx, base, kSetVehicleEngineHealth, {vehicle, F(1000.0f)});
  MarkCheat(ctx, base);
  REXLOG_INFO("[cheats] repair {:08X}", vehicle);
}

void AddMoney(PPCContext& ctx, uint8_t* base, uint32_t ped, int64_t amount) {
  const char* stat = nullptr;
  if (Call(ctx, base, kIsPedModel, {ped, Joaat("player_zero")}) & 0xFF) stat = "SP0_TOTAL_CASH";
  else if (Call(ctx, base, kIsPedModel, {ped, Joaat("player_one")}) & 0xFF) stat = "SP1_TOTAL_CASH";
  else if (Call(ctx, base, kIsPedModel, {ped, Joaat("player_two")}) & 0xFF) stat = "SP2_TOTAL_CASH";
  if (!stat) {
    REXLOG_INFO("[cheats] money: the player is none of the three");
    return;
  }
  const uint32_t out = Scratch(ctx);
  Store32(base, out, 0);
  Call(ctx, base, kStatGetInt, {Joaat(stat), out, uint32_t(-1)});
  const int64_t before = int32_t(Load32(base, out));
  const int64_t after = std::clamp<int64_t>(before + amount, 0, std::numeric_limits<int32_t>::max());
  Call(ctx, base, kStatSetInt, {Joaat(stat), uint32_t(int32_t(after)), 1});
  Store32(base, out, 0);
  Call(ctx, base, kStatGetInt, {Joaat(stat), out, uint32_t(-1)});
  MarkCheat(ctx, base);
  REXLOG_INFO("[cheats] money {}: {} -> {}", stat, before, int32_t(Load32(base, out)));
}

template <class Set>
void TickToggle(PPCContext& ctx, uint8_t* base, uint32_t ped, Toggle& toggle, Rule rule, std::string_view name,
                const Set& set) {
  if (!toggle.on) return;
  if (const char* why = Denial(ctx, base, ped, rule, false)) {
    toggle.on = false;
    set(false);
    Notify(ctx, base, why);
    REXLOG_INFO("[cheats] {} ended by the game's cheat rules ({})", name, why);
    return;
  }
  set(true);
}

void TickToggles(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  if (!g_god.on && !g_ammo.on && !g_never_wanted.on && !g_freeze.on) return;
  const uint32_t player = Call(ctx, base, kPlayerId, {});
  TickToggle(ctx, base, ped, g_god, Rule::kInvincible, "invincible",
             [&](bool on) { Call(ctx, base, kSetPlayerInvincible, {player, uint32_t(on)}); });
  TickToggle(ctx, base, ped, g_ammo, Rule::kAmmo, "infinite ammo",
             [&](bool on) { Call(ctx, base, kSetPedInfiniteAmmoClip, {ped, uint32_t(on)}); });
  TickToggle(ctx, base, ped, g_never_wanted, Rule::kWanted, "never wanted", [&](bool on) {
    if (on && Call(ctx, base, kGetPlayerWantedLevel, {player})) Call(ctx, base, kClearPlayerWantedLevel, {player});
  });
  TickToggle(ctx, base, ped, g_freeze, Rule::kWorld, "freeze time",
             [&](bool on) { Call(ctx, base, kPauseClock, {uint32_t(on)}); });
}

}  // namespace

bool Run(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line) {
  std::istringstream in(line);
  std::string cmd;
  in >> cmd;
  if (cmd == "code") {
    std::string name;
    in >> name;
    TypeCode(ctx, base, name);
  } else if (cmd == "codetest") {
    std::string name;
    in >> name;
    const std::string letters = TypeCode(ctx, base, name);
    const uint32_t matched =
        Call(ctx, base, kHasCheatWithHashBeenActivated, {Joaat(letters), uint32_t(letters.size())}) & 0xFF;
    REXLOG_INFO("[cheats] codetest {}: the game's check answers {}", name, matched);
  } else if (cmd == "waypoint") {
    StartWaypoint(ctx, base);
  } else if (cmd == "go") {
    float x = 0, y = 0, z = 0, heading = 0;
    in >> x >> y >> z;
    const uint32_t entity = PlayerEntity(ctx, base, ped);
    Place(ctx, base, entity, x, y, z);
    if (in >> heading) {
      Call(ctx, base, kSetEntityHeading, {entity, F(heading)});
      Call(ctx, base, kSetGameplayCamRelativeHeading, {F(0.0f)});
      REXLOG_INFO("[cheats] go {:.1f} {:.1f} {:.1f} heading {:.1f}", x, y, z, heading);
    } else {
      REXLOG_INFO("[cheats] go {:.1f} {:.1f} {:.1f}", x, y, z);
    }
  } else if (cmd == "vehicle" || cmd == "spawn") {
    std::string name;
    in >> name;
    RequestVehicle(ctx, base, name);
    if (cmd == "spawn") MarkCheat(ctx, base);
  } else if (cmd == "repair") {
    Repair(ctx, base, ped);
  } else if (cmd == "wanted") {
    Call(ctx, base, kClearPlayerWantedLevel, {Call(ctx, base, kPlayerId, {})});
    MarkCheat(ctx, base);
    REXLOG_INFO("[cheats] wanted level cleared");
  } else if (cmd == "money") {
    int64_t amount = 0;
    in >> amount;
    AddMoney(ctx, base, ped, amount);
  } else if (cmd == "hour") {
    uint32_t hour = 0;
    in >> hour;
    Call(ctx, base, kSetClockTime, {hour, 0u, 0u});
    REXLOG_INFO("[cheats] hour {}", hour);
  } else if (cmd == "freezetime") {
    g_freeze.on = Flag(in);
    Call(ctx, base, kPauseClock, {uint32_t(g_freeze.on)});
    REXLOG_INFO("[cheats] freeze time {}", g_freeze.on.load());
  } else if (cmd == "weathergame") {
    Call(ctx, base, kClearWeatherTypePersist, {});
    REXLOG_INFO("[cheats] weather back to the game's");
  } else if (cmd == "god") {
    g_god.on = Flag(in);
    Call(ctx, base, kSetPlayerInvincible, {Call(ctx, base, kPlayerId, {}), uint32_t(g_god.on)});
    if (g_god.on) MarkCheat(ctx, base);
    REXLOG_INFO("[cheats] invincible {}", g_god.on.load());
  } else if (cmd == "ammo") {
    g_ammo.on = Flag(in);
    Call(ctx, base, kSetPedInfiniteAmmoClip, {ped, uint32_t(g_ammo.on)});
    if (g_ammo.on) MarkCheat(ctx, base);
    REXLOG_INFO("[cheats] infinite ammo {}", g_ammo.on.load());
  } else if (cmd == "neverwanted") {
    g_never_wanted.on = Flag(in);
    if (g_never_wanted.on) MarkCheat(ctx, base);
    REXLOG_INFO("[cheats] never wanted {}", g_never_wanted.on.load());
  } else {
    return false;
  }
  return true;
}

void Tick(PPCContext& ctx, uint8_t* base, uint32_t ped, Clock::time_point now) {
  TickVehicle(ctx, base, ped, now);
  TickWaypoint(ctx, base, ped, now);
  TickToggles(ctx, base, ped);
  TickCodeCheck(base, now);
}

bool Busy() { return g_vehicle.model || g_waypoint.active; }

uint32_t GlobalAddress(uint32_t index) { return Guest32(kScriptGlobals + 4 * (index >> 18)) + 4 * (index & 0x3FFFF); }

bool Refused(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line) {
  std::istringstream in(line);
  std::string cmd;
  int value = 1;
  in >> cmd;
  const bool turning_on = !(in >> value) || value != 0;
  Rule rule;
  if (!RuleOf(cmd, turning_on, rule)) return false;
  const char* why = Denial(ctx, base, ped, rule, true);
  if (!why) return false;
  Notify(ctx, base, why);
  REXLOG_INFO("[cheats] {}: refused by the game's cheat rules ({})", line, why);
  return true;
}

bool ToggleOn(std::string_view command) {
  if (command == "god") return g_god.on;
  if (command == "ammo") return g_ammo.on;
  if (command == "neverwanted") return g_never_wanted.on;
  if (command == "freezetime") return g_freeze.on;
  return false;
}

}  // namespace gtav::cheats
