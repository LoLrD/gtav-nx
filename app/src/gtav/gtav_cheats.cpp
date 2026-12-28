#include "gtav_cheats.h"

#include "../game_menu.h"
#include "gtav_script_call.h"
#include "menu/game_menu.h"
#include "online/online.h"

#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_dialog.h>

#include <algorithm>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstring>
#include <iterator>
#include <limits>
#include <mutex>
#include <sstream>
#include <string_view>
#include <utility>

REX_EXTERN(sub_824F5DF8);
REX_EXTERN(sub_82C6DB48);
REX_EXTERN(sub_82C76970);
REX_EXTERN(sub_82C77D10);
REX_EXTERN(sub_82C77D60);
REX_EXTERN(sub_82C77DE0);
REX_EXTERN(sub_82C77DF8);
REX_EXTERN(sub_82C78AA0);
REX_EXTERN(sub_82C7A988);
REX_EXTERN(sub_82C7B318);
REX_EXTERN(sub_82C80038);
REX_EXTERN(sub_82C80458);
REX_EXTERN(sub_82C808C8);
REX_EXTERN(sub_82C808F8);
REX_EXTERN(sub_82C816E0);
REX_EXTERN(sub_82C81768);
REX_EXTERN(sub_82C81A20);
REX_EXTERN(sub_82C824D8);
REX_EXTERN(sub_82C82E10);
REX_EXTERN(sub_82C835F0);
REX_EXTERN(sub_82C83660);
REX_EXTERN(sub_82C870B0);
REX_EXTERN(sub_82C871C0);
REX_EXTERN(sub_82C87678);
REX_EXTERN(sub_82C87798);
REX_EXTERN(__imp__sub_82C88120);
REX_EXTERN(__imp__sub_82C88340);
REX_EXTERN(sub_82C88C78);
REX_EXTERN(sub_82C91D08);
REX_EXTERN(sub_82C9ADD8);
REX_EXTERN(sub_82C9AF18);
REX_EXTERN(sub_82C9BC60);
REX_EXTERN(sub_82C9BE78);
REX_EXTERN(sub_82C9BF30);
REX_EXTERN(sub_82C9C000);
REX_EXTERN(sub_82C9C068);
REX_EXTERN(sub_82C9C078);
REX_EXTERN(sub_82C9C088);
REX_EXTERN(sub_82C9C280);
REX_EXTERN(sub_82CA5198);
REX_EXTERN(sub_82CACA20);
REX_EXTERN(sub_82CD6E70);
REX_EXTERN(__imp__sub_82CDBB10);
REX_EXTERN(sub_82CE3F60);
REX_EXTERN(sub_82CE41B0);
REX_EXTERN(sub_82CE60F0);
REX_EXTERN(sub_82CE8B18);
REX_EXTERN(sub_82CE8C10);
REX_EXTERN(sub_82CE8CD0);
REX_EXTERN(sub_82CE9818);
REX_EXTERN(sub_82CE9928);
REX_EXTERN(sub_82CE9A20);
REX_EXTERN(sub_82CE9FF8);
REX_EXTERN(sub_82CEA030);
REX_EXTERN(sub_82CEBF80);
REX_EXTERN(sub_82CF0A90);
REX_EXTERN(sub_82CF0AE0);
REX_EXTERN(sub_82CF0B50);
REX_EXTERN(sub_82CF0CC0);
REX_EXTERN(sub_82CF0D10);
REX_EXTERN(sub_82CF11B0);
REX_EXTERN(sub_82CF1220);
REX_EXTERN(sub_82D0BE60);
REX_EXTERN(sub_82D0BF30);
REX_EXTERN(sub_82D0BF80);
REX_EXTERN(sub_82D0C350);
REX_EXTERN(sub_82D0C3C8);
REX_EXTERN(sub_82D0C3D8);
REX_EXTERN(sub_82D0C510);
REX_EXTERN(sub_82D0C720);
REX_EXTERN(sub_82D0C9A0);
REX_EXTERN(sub_82D0CB88);
REX_EXTERN(sub_82D0CD48);
REX_EXTERN(sub_82D0E450);
REX_EXTERN(sub_82D0F2F8);
REX_EXTERN(sub_82D132E8);
REX_EXTERN(sub_82D19448);
REX_EXTERN(sub_82D197D0);
REX_EXTERN(sub_82D1CD70);
REX_EXTERN(sub_82D1FEC8);
REX_EXTERN(sub_82D3D8B8);
REX_EXTERN(sub_82D4E168);
REX_EXTERN(sub_82D4EC90);
REX_EXTERN(sub_82D4FCB8);
REX_EXTERN(sub_82D503C8);
REX_EXTERN(sub_82D503D8);
REX_EXTERN(sub_82D50A58);
REX_EXTERN(sub_82D574B8);
REX_EXTERN(sub_82D574F8);
REX_EXTERN(sub_82D575D0);
REX_EXTERN(sub_82D575F0);
REX_EXTERN(sub_82D577D8);
REX_EXTERN(sub_82D57A40);
REX_EXTERN(sub_82D57B90);
REX_EXTERN(sub_82D57C80);
REX_EXTERN(sub_82D57F58);
REX_EXTERN(sub_82D57F70);
REX_EXTERN(sub_82D5BFD0);
REX_EXTERN(sub_82D5C080);
REX_EXTERN(sub_82D5C0C8);
REX_EXTERN(sub_82D5C118);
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
constexpr auto kGetClockHours = sub_82C77DE0;
constexpr auto kGetClockMinutes = sub_82C77DF8;
constexpr auto kIsCutscenePlaying = sub_82C78AA0;
constexpr auto kGetNumDlcWeapons = sub_82C7A988;
constexpr auto kDoesEntityExist = sub_82C7B318;
constexpr auto kBeginTextCommandThefeedPost = sub_82C80038;
constexpr auto kEndTextCommandThefeedPostTicker = sub_82C80458;
constexpr auto kAddTextComponentSubstringTextLabel = sub_82C808C8;
constexpr auto kAddTextComponentSubstringPlayerName = sub_82C808F8;
constexpr auto kGetWaypointBlipEnumId = sub_82C816E0;
constexpr auto kGetFirstBlipInfoId = sub_82C81768;
constexpr auto kGetBlipInfoIdCoord = sub_82C81A20;
constexpr auto kDoesBlipExist = sub_82C824D8;
constexpr auto kIsHudComponentActive = sub_82C82E10;
constexpr auto kIsPauseMenuActive = sub_82C835F0;
constexpr auto kGetPauseMenuState = sub_82C83660;
constexpr auto kGetNextWeatherTypeHashName = sub_82C870B0;
constexpr auto kSetWeatherTypeNowPersist = sub_82C871C0;
constexpr auto kGetGameTimer = sub_82C87678;
constexpr auto kGetGroundZFor3dCoord = sub_82C87798;
constexpr auto kIsAutoSaveInProgress = __imp__sub_82C88120;
constexpr auto kIsMemoryCardInUse = __imp__sub_82C88340;
constexpr auto kHasCheatWithHashBeenActivated = sub_82C88C78;
constexpr auto kGetDlcWeaponData = sub_82C91D08;
constexpr auto kGetEntityCoords = sub_82C9ADD8;
constexpr auto kGetEntityHeading = sub_82C9AF18;
constexpr auto kFreezeEntityPosition = sub_82C9BC60;
constexpr auto kSetVehicleAsNoLongerNeeded = sub_82C9BE78;
constexpr auto kSetEntityCollision = sub_82C9BF30;
constexpr auto kSetEntityCoordsNoOffset = sub_82C9C000;
constexpr auto kSetEntityHeading = sub_82C9C068;
constexpr auto kSetEntityHealth = sub_82C9C078;
constexpr auto kSetEntityInvincible = sub_82C9C088;
constexpr auto kSetEntityVisible = sub_82C9C280;
constexpr auto kIsStuntJumpInProgress = sub_82CA5198;
constexpr auto kSetEntityAsMissionEntity = sub_82CACA20;
constexpr auto kStatSetCheatIsActive = sub_82CD6E70;
constexpr auto kNetworkIsGameInProgress = __imp__sub_82CDBB10;
constexpr auto kIsControlPressed = sub_82CE3F60;
constexpr auto kIsDisabledControlPressed = sub_82CE41B0;
constexpr auto kCreatePed = sub_82CE60F0;
constexpr auto kClearPlayerWantedLevel = sub_82CE8B18;
constexpr auto kGetPlayerWantedLevel = sub_82CE8C10;
constexpr auto kIsPlayerPlaying = sub_82CE8CD0;
constexpr auto kIsPlayerControlOn = sub_82CE9818;
constexpr auto kIsPlayerBeingArrested = sub_82CE9928;
constexpr auto kPlayerId = sub_82CE9A20;
constexpr auto kIsSystemUiBeingDisplayed = sub_82CE9FF8;
constexpr auto kSetPlayerInvincible = sub_82CEA030;
constexpr auto kGetHashOfThisScriptName = sub_82CEBF80;
constexpr auto kHasModelLoaded = sub_82CF0A90;
constexpr auto kSetModelAsNoLongerNeeded = sub_82CF0AE0;
constexpr auto kIsModelInCdimage = sub_82CF0B50;
constexpr auto kRequestModel = sub_82CF0CC0;
constexpr auto kRequestCollisionAtCoord = sub_82CF0D10;
constexpr auto kIsSafeToStartPlayerSwitch = sub_82CF11B0;
constexpr auto kIsPlayerSwitchInProgress = sub_82CF1220;
constexpr auto kDeletePed = sub_82D0BE60;
constexpr auto kIsPedInAnyVehicle = sub_82D0BF30;
constexpr auto kIsPedInjured = sub_82D0BF80;
constexpr auto kIsPedModel = sub_82D0C350;
constexpr auto kSetPedArmour = sub_82D0C3C8;
constexpr auto kSetPedIntoVehicle = sub_82D0C3D8;
constexpr auto kGetVehiclePedIsIn = sub_82D0C510;
constexpr auto kIsPedSittingInAnyVehicle = sub_82D0C720;
constexpr auto kGetPedArmour = sub_82D0C9A0;
constexpr auto kIsPedInParachuteFreeFall = sub_82D0CB88;
constexpr auto kGetPedParachuteState = sub_82D0CD48;
constexpr auto kIsPedInAnyTrain = sub_82D0E450;
constexpr auto kIsPedRagdoll = sub_82D0F2F8;
constexpr auto kChangePlayerPed = sub_82D132E8;
constexpr auto kStatSetInt = sub_82D19448;
constexpr auto kStatGetInt = sub_82D197D0;
constexpr auto kSetBlockingOfNonTemporaryEvents = sub_82D1CD70;
constexpr auto kGetNumberOfThreadsRunningTheScriptWithThisHash = sub_82D1FEC8;
constexpr auto kClearPedTasksImmediately = sub_82D3D8B8;
constexpr auto kSetVehicleOnGroundProperly = sub_82D4E168;
constexpr auto kGetPedInVehicleSeat = sub_82D4EC90;
constexpr auto kSetVehicleDirtLevel = sub_82D4FCB8;
constexpr auto kSetVehicleFixed = sub_82D503C8;
constexpr auto kSetVehicleDeformationFixed = sub_82D503D8;
constexpr auto kSetVehicleEngineHealth = sub_82D50A58;
constexpr auto kGetPedWeapontypeInSlot = sub_82D574B8;
constexpr auto kGetAmmoInPedWeapon = sub_82D574F8;
constexpr auto kSetPedInfiniteAmmoClip = sub_82D575D0;
constexpr auto kGiveDelayedWeaponToPed = sub_82D575F0;
constexpr auto kGetAmmoInClip = sub_82D577D8;
constexpr auto kGetSelectedPedWeapon = sub_82D57A40;
constexpr auto kGiveWeaponComponentToPed = sub_82D57B90;
constexpr auto kHasPedGotWeaponComponent = sub_82D57C80;
constexpr auto kSetPedWeaponTintIndex = sub_82D57F58;
constexpr auto kGetPedWeaponTintIndex = sub_82D57F70;
constexpr auto kSetCurrentPedWeapon = sub_82D5BFD0;
constexpr auto kHasPedGotWeapon = sub_82D5C080;
constexpr auto kGiveWeaponToPed = sub_82D5C0C8;
constexpr auto kSetAmmoInClip = sub_82D5C118;
constexpr auto kCreateVehicle = sub_82D5CBC8;

constexpr uint32_t kScriptGlobals = 0x83DDD930;
constexpr uint32_t kCheatBlocks = 20179;
constexpr uint32_t kCodesOn = 20180;
constexpr uint32_t kCodesUsed = 20181;
constexpr uint32_t kMissionType = 30322;
constexpr int32_t kNoMission = 12;
constexpr uint32_t kCheatsOff = 79808;
constexpr uint32_t kGameState = 81551;
constexpr uint32_t kPhoneState = 10435;
constexpr uint32_t kMissionDenied = 94706;
constexpr uint32_t kCandidateCount = 30283;
constexpr uint32_t kCandidates = 30289;
constexpr int32_t kMaxCandidates = 8;
constexpr uint32_t kAutosaveRequests = 81600;
constexpr uint32_t kQuickSave = 1691;
constexpr uint32_t kHeroWatch = 115976;
constexpr uint32_t kWheel = 13112;
constexpr uint32_t kWheelHudAllowed = kWheel + 4;
constexpr uint32_t kWheelSkydiveAllowed = kWheel + 12;
constexpr uint32_t kWheelOff[] = {kWheel + 5, kWheel + 6, kWheel + 11, kWheel + 17};
constexpr uint32_t kWheelBlocks[] = {60775, 60783, 86849, 59699, 47382, 79598};
constexpr uint32_t kWheelEvents = 81894;
constexpr uint32_t kWheelState = 60769;
constexpr uint32_t kWheelPause = 17866;
constexpr uint32_t kWheelScripts[] = {0xAB140056, 0xFD0013B3};
constexpr uint32_t kCharacterWheel = 19;
constexpr uint32_t kWeaponWheelHud = 19;
constexpr uint32_t kRadioWheelHud = 16;
constexpr uint32_t kCreatedPedType = 26;
constexpr int32_t kSeats = 8;
constexpr uint32_t kDlcWeaponDataSize = 1024;
constexpr int kAllCheats = 23;
constexpr int kPlayerCheats = 21;
constexpr int kWorldCheats = 22;
constexpr uint32_t kCodeKeys = 0x83A6D250;
constexpr size_t kCodeLength = 19;
constexpr float kRadians = 0.0174532925f;
constexpr std::string_view kCommands[] = {
    "code",   "codetest", "waypoint", "go",      "vehicle", "spawn",       "car",         "character",
    "hero",   "repair",   "wanted",   "money",   "hour",    "freezetime",  "weather",     "weathergame",
    "god",    "ammo",     "health",   "weapon",  "invincible", "neverwanted", "off"};

constexpr int kNoBit = -1;

struct Code {
  std::string_view name, buttons;
  int block, on;
};

constexpr std::string_view kWeaponSlots[] = {
    "SLOT_UNARMED",      "SLOT_KNIFE",         "SLOT_NIGHTSTICK",     "SLOT_HAMMER",         "SLOT_BAT",
    "SLOT_CROWBAR",      "SLOT_GOLFCLUB",      "SLOT_STUNGUN",        "SLOT_PISTOL",         "SLOT_COMBATPISTOL",
    "SLOT_APPISTOL",     "SLOT_MICROSMG",      "SLOT_SMG",            "SLOT_ASSAULTRIFLE",   "SLOT_CARBINERIFLE",
    "SLOT_ADVANCEDRIFLE", "SLOT_MG",           "SLOT_COMBATMG",       "SLOT_PUMPSHOTGUN",    "SLOT_SAWNOFFSHOTGUN",
    "SLOT_ASSAULTSHOTGUN", "SLOT_SNIPERRIFLE", "SLOT_HEAVYSNIPER",    "SLOT_GRENADELAUNCHER", "SLOT_RPG",
    "SLOT_MINIGUN",      "SLOT_GRENADE",       "SLOT_STICKYBOMB",     "SLOT_SMOKEGRENADE",   "SLOT_MOLOTOV",
    "SLOT_FIREEXTINGUISHER", "SLOT_PETROLCAN", "SLOT_PARACHUTE",      "SLOT_DIGISCANNER",    "SLOT_OBJECT",
    "SLOT_ASSAULTSMG",   "SLOT_BULLPUPSHOTGUN", "SLOT_PISTOL50"};

struct WeaponParts {
  std::string_view weapon;
  std::string_view components[7];
};

constexpr WeaponParts kWeaponParts[] = {
    {"WEAPON_PISTOL", {"COMPONENT_PISTOL_CLIP_01", "COMPONENT_PISTOL_CLIP_02", "COMPONENT_AT_PI_FLSH", "COMPONENT_AT_PI_SUPP"}},
    {"WEAPON_COMBATPISTOL",
     {"COMPONENT_COMBATPISTOL_CLIP_01", "COMPONENT_COMBATPISTOL_CLIP_02", "COMPONENT_AT_PI_FLSH", "COMPONENT_AT_PI_SUPP"}},
    {"WEAPON_APPISTOL",
     {"COMPONENT_APPISTOL_CLIP_01", "COMPONENT_APPISTOL_CLIP_02", "COMPONENT_AT_PI_FLSH", "COMPONENT_AT_PI_SUPP"}},
    {"WEAPON_PISTOL50",
     {"COMPONENT_PISTOL50_CLIP_01", "COMPONENT_PISTOL50_CLIP_02", "COMPONENT_AT_PI_FLSH", "COMPONENT_AT_AR_SUPP_02"}},
    {"WEAPON_MICROSMG",
     {"COMPONENT_MICROSMG_CLIP_01", "COMPONENT_MICROSMG_CLIP_02", "COMPONENT_AT_PI_FLSH", "COMPONENT_AT_SCOPE_MACRO",
      "COMPONENT_AT_AR_SUPP_02"}},
    {"WEAPON_SMG",
     {"COMPONENT_SMG_CLIP_01", "COMPONENT_SMG_CLIP_02", "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_PI_SUPP",
      "COMPONENT_AT_SCOPE_MACRO", "COMPONENT_AT_AR_AFGRIP"}},
    {"WEAPON_ASSAULTSMG",
     {"COMPONENT_ASSAULTSMG_CLIP_01", "COMPONENT_ASSAULTSMG_CLIP_02", "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_SCOPE_MACRO",
      "COMPONENT_AT_AR_SUPP_02"}},
    {"WEAPON_COMBATPDW",
     {"COMPONENT_COMBATPDW_CLIP_01", "COMPONENT_COMBATPDW_CLIP_02", "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_SCOPE_SMALL",
      "COMPONENT_AT_AR_AFGRIP"}},
    {"WEAPON_ASSAULTRIFLE",
     {"COMPONENT_ASSAULTRIFLE_CLIP_01", "COMPONENT_ASSAULTRIFLE_CLIP_02", "COMPONENT_AT_AR_AFGRIP",
      "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_SCOPE_MACRO", "COMPONENT_AT_AR_SUPP_02"}},
    {"WEAPON_CARBINERIFLE",
     {"COMPONENT_CARBINERIFLE_CLIP_01", "COMPONENT_CARBINERIFLE_CLIP_02", "COMPONENT_AT_RAILCOVER_01",
      "COMPONENT_AT_AR_AFGRIP", "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_SCOPE_MEDIUM", "COMPONENT_AT_AR_SUPP"}},
    {"WEAPON_ADVANCEDRIFLE",
     {"COMPONENT_ADVANCEDRIFLE_CLIP_01", "COMPONENT_ADVANCEDRIFLE_CLIP_02", "COMPONENT_AT_AR_FLSH",
      "COMPONENT_AT_SCOPE_SMALL", "COMPONENT_AT_AR_SUPP"}},
    {"WEAPON_MG", {"COMPONENT_MG_CLIP_01", "COMPONENT_MG_CLIP_02", "COMPONENT_AT_SCOPE_SMALL", "COMPONENT_AT_AR_AFGRIP"}},
    {"WEAPON_COMBATMG",
     {"COMPONENT_COMBATMG_CLIP_01", "COMPONENT_COMBATMG_CLIP_02", "COMPONENT_AT_AR_AFGRIP", "COMPONENT_AT_SCOPE_MEDIUM"}},
    {"WEAPON_PUMPSHOTGUN", {"COMPONENT_AT_SR_SUPP", "COMPONENT_AT_AR_FLSH"}},
    {"WEAPON_ASSAULTSHOTGUN",
     {"COMPONENT_ASSAULTSHOTGUN_CLIP_01", "COMPONENT_ASSAULTSHOTGUN_CLIP_02", "COMPONENT_AT_AR_AFGRIP",
      "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_AR_SUPP"}},
    {"WEAPON_BULLPUPSHOTGUN", {"COMPONENT_AT_AR_AFGRIP", "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_AR_SUPP_02"}},
    {"WEAPON_SNIPERRIFLE",
     {"COMPONENT_SNIPERRIFLE_CLIP_01", "COMPONENT_AT_SCOPE_LARGE", "COMPONENT_AT_SCOPE_MAX", "COMPONENT_AT_AR_SUPP_02"}},
    {"WEAPON_HEAVYSNIPER", {"COMPONENT_HEAVYSNIPER_CLIP_01", "COMPONENT_AT_SCOPE_LARGE", "COMPONENT_AT_SCOPE_MAX"}},
    {"WEAPON_GRENADELAUNCHER", {"COMPONENT_AT_AR_AFGRIP", "COMPONENT_AT_AR_FLSH", "COMPONENT_AT_SCOPE_SMALL"}},
    {"WEAPON_MINIGUN", {"COMPONENT_MINIGUN_CLIP_01"}},
};

constexpr Code kCodes[] = {
    {"INVINCIBILITY", "RIGHT A RIGHT LEFT RIGHT RB RIGHT LEFT A Y", 15, 15},
    {"HEALTH_ARMOR", "B LB Y RT A X B RIGHT X LB LB LB", 6, kNoBit},
    {"WEAPONS", "Y RT LEFT LB A RIGHT Y DOWN X LB LB LB", 4, kNoBit},
    {"ABILITY", "A A X RB LB A RIGHT LEFT A", 7, kNoBit},
    {"WANTED_DOWN", "RB RB B RT RIGHT LEFT RIGHT LEFT RIGHT LEFT", 9, kNoBit},
    {"WANTED_UP", "RB RB B RT LEFT RIGHT LEFT RIGHT LEFT RIGHT", 8, kNoBit},
    {"WEATHER", "RT A LB LB LT LT LT X", 5, kNoBit},
    {"SLOWMO", "Y LEFT RIGHT RIGHT X RT RB", 16, 16},
    {"SLOWMO_AIM", "X LT RB Y LEFT X LT RIGHT A", 16, 19},
    {"EXPLOSIVE_AMMO", "RIGHT X A LEFT RB RT LEFT RIGHT RIGHT LB LB LB", 11, 11},
    {"FLAMING_BULLETS", "LB RB X RB LEFT RT RB LEFT X RIGHT LB LB", 12, 12},
    {"EXPLOSIVE_MELEE", "RIGHT LEFT A Y RB B B B LT", 13, 13},
    {"SUPER_JUMP", "LEFT LEFT Y Y RIGHT RIGHT LEFT RIGHT X RB RT", 0, 0},
    {"FAST_RUN", "Y LEFT RIGHT RIGHT LT LB X", 2, 2},
    {"FAST_SWIM", "LEFT LEFT LB RIGHT RIGHT RT LEFT LT RIGHT", 3, 3},
    {"SKYFALL", "LB LT RB RT LEFT RIGHT LEFT RIGHT LB LT RB RT LEFT RIGHT LEFT RIGHT", 17, 17},
    {"DRUNK", "Y RIGHT RIGHT LEFT RIGHT X B LEFT", 18, 18},
    {"MOON_GRAVITY", "LEFT LEFT LB RB LB RIGHT LEFT LB LEFT", 14, kNoBit},
    {"SLIDEY_CARS", "Y RB RB LEFT RB LB RT LB", 1, 1},
    {"PARACHUTE", "LEFT RIGHT LB LT RB RT RT LEFT LEFT RIGHT LB", 10, kNoBit},
    {"BUZZARD", "B B LB B B B LB LT RB Y B Y", 20, kNoBit},
    {"COMET", "RB B RT RIGHT LB LT A A X RB", 20, kNoBit},
    {"SANCHEZ", "B A LB B B LB B RB RT LT LB LB", 20, kNoBit},
    {"TRASHMASTER", "B RB B RB LEFT LEFT RB LB B RIGHT", 20, kNoBit},
    {"LIMO", "RT RIGHT LT LEFT LEFT RB LB B RIGHT", 20, kNoBit},
    {"STUNT_PLANE", "B RIGHT LB LT LEFT RB LB LB LEFT LEFT A Y", 20, kNoBit},
    {"CADDY", "B LB LEFT RB LT A RB LB B A", 20, kNoBit},
    {"RAPID_GT", "RT LB B RIGHT LB RB RIGHT LEFT B RT", 20, kNoBit},
    {"DUSTER", "RIGHT LEFT RB RB RB LEFT Y Y A B LB LB", 20, kNoBit},
    {"PCJ600", "RB RIGHT LEFT RIGHT RT LEFT RIGHT X RIGHT LT LB LB", 20, kNoBit},
    {"BMX", "LEFT LEFT RIGHT RIGHT LEFT RIGHT X B Y RB RT", 20, kNoBit},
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

struct Character {
  std::string want_name, name;
  uint32_t want = 0;
  Clock::time_point until{};
  uint32_t hero = 0;
  uint32_t ped = 0;
  Clock::time_point wheel{};
};

enum class Rule { kTeleport, kInvincible, kAmmo, kWanted, kVehicle, kRepair, kMoney, kWorld, kCharacter };

struct Toggle {
  std::atomic<bool> on{false};
};

Waypoint g_waypoint;
CodeCheck g_code_check;
PendingVehicle g_vehicle;
Character g_character;
std::atomic<bool> g_wear_ready{false};
uint32_t g_dlc_weapon_data = 0;
Toggle g_god;
Toggle g_ammo;
Toggle g_never_wanted;
Toggle g_freeze;
std::string g_weather;
Clock::time_point g_codes_stop{};
Clock::time_point g_last_tick{};
Clock::time_point g_wait_until{};
std::mutex g_state_mutex;
State g_state;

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

uint32_t Guest32(uint32_t address) {
  const auto* p = rex::system::kernel_memory()->TranslateVirtual<const uint8_t*>(address);
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

int32_t Global(uint32_t index) { return int32_t(Guest32(GlobalAddress(index))); }

bool ScriptRunning(PPCContext& ctx, uint8_t* base, std::string_view name) {
  return Call(ctx, base, kGetNumberOfThreadsRunningTheScriptWithThisHash, {Joaat(name)}) > 0;
}

bool MissionType(int32_t type) {
  return type == 0 || type == 2 || type == 3 || type == 4 || type == 8 || type == 9 || type == 10;
}

bool MissionComing() {
  if (MissionType(Global(kMissionType)) || Global(kMissionDenied) != 0) return true;
  const int32_t count = std::min(Global(kCandidateCount), kMaxCandidates);
  for (int32_t i = 0; i < count; ++i)
    if (MissionType(Global(kCandidates + 3 + 4 * uint32_t(i)))) return true;
  return false;
}

bool SaveComing() { return Global(kAutosaveRequests) > 0 || Global(kQuickSave) != 0; }

bool WheelOff() {
  return std::any_of(std::begin(kWheelOff), std::end(kWheelOff), [](uint32_t at) { return Global(at) != 0; });
}

bool WheelBlocked(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  const uint32_t player = Call(ctx, base, kPlayerId, {});
  const auto hud = [&](uint32_t component) {
    return (Call(ctx, base, kIsHudComponentActive, {component}) & 0xFF) && !Global(kWheelHudAllowed);
  };
  const auto skydive = [&] {
    return !Global(kWheelSkydiveAllowed) && ((Call(ctx, base, kIsPedInParachuteFreeFall, {ped}) & 0xFF) ||
                                             int32_t(Call(ctx, base, kGetPedParachuteState, {ped})) != -1);
  };
  return (Call(ctx, base, kIsPedInjured, {ped}) & 0xFF) ||
         (Call(ctx, base, kIsPlayerBeingArrested, {player, 1}) & 0xFF) ||
         (Call(ctx, base, kIsPedRagdoll, {ped}) & 0xFF) ||
         ((Call(ctx, base, kIsPedInAnyVehicle, {ped, 0}) & 0xFF) &&
          !(Call(ctx, base, kIsPedSittingInAnyVehicle, {ped}) & 0xFF)) ||
         !(Call(ctx, base, kIsSafeToStartPlayerSwitch, {}) & 0xFF) ||
         (Call(ctx, base, kIsPlayerSwitchInProgress, {}) & 0xFF) || skydive() || WheelOff() ||
         std::any_of(std::begin(kWheelBlocks), std::end(kWheelBlocks), [](uint32_t at) { return Global(at) != 0; }) ||
         Global(kCheatsOff) == 1 || Global(kWheelEvents) > 0 || Global(kWheelState) == 4 ||
         Global(kWheelState) == 5 || Global(kPhoneState) > 3 ||
         std::any_of(std::begin(kWheelScripts), std::end(kWheelScripts),
                     [&](uint32_t script) {
                       return Call(ctx, base, kGetNumberOfThreadsRunningTheScriptWithThisHash, {script}) > 0;
                     }) ||
         int32_t(Call(ctx, base, kGetGameTimer, {})) <= Global(kWheelPause) + 100 ||
         (Call(ctx, base, kIsCutscenePlaying, {}) & 0xFF) || (Call(ctx, base, kIsPauseMenuActive, {}) & 0xFF) ||
         Call(ctx, base, kGetPauseMenuState, {}) != 0 || (Call(ctx, base, kIsSystemUiBeingDisplayed, {}) & 0xFF) ||
         (Call(ctx, base, kIsStuntJumpInProgress, {}) & 0xFF) || hud(kWeaponWheelHud) || hud(kRadioWheelHud) ||
         (Call(ctx, base, kIsPedInAnyTrain, {ped}) & 0xFF);
}

bool EnteringBlocked(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  const uint32_t player = Call(ctx, base, kPlayerId, {});
  const int32_t state = Global(kGameState);
  return (Call(ctx, base, kIsPedInjured, {ped}) & 0xFF) || !(Call(ctx, base, kIsPlayerPlaying, {player}) & 0xFF) ||
         !(Call(ctx, base, kIsPlayerControlOn, {player}) & 0xFF) ||
         (Call(ctx, base, kIsPlayerSwitchInProgress, {}) & 0xFF) || state < 10 || state > 13;
}

struct Rules {
  int32_t blocks = 0;
  bool mission = false, phone = false;

  bool Blocked(int group, int bit) const { return ((blocks >> kAllCheats) | (blocks >> group) | (blocks >> bit)) & 1; }
  const char* Player(int bit) const {
    if (mission) return "CHEAT_MISSION_DENIED";
    if (phone) return "CHEAT_PHONE_DENIED";
    return bit >= 0 && Blocked(kPlayerCheats, bit) ? "CHEAT_NOT_NOW" : nullptr;
  }
  const char* World(int bit, bool also) const {
    if (Blocked(kWorldCheats, bit) || also) return "CHEAT_NOT_NOW";
    return phone ? "CHEAT_PHONE_DENIED" : nullptr;
  }
};

Rules RulesNow(PPCContext& ctx, uint8_t* base, bool entering) {
  const int32_t blocks = Global(kCheatBlocks);
  return {g_codes_stop == Clock::time_point{} ? blocks : blocks & ~(1 << kAllCheats),
          MissionType(Global(kMissionType)) || Global(kMissionDenied) != 0,
          entering && (ScriptRunning(ctx, base, "cellphone_flashhand") || Global(kPhoneState) > 3)};
}

const char* Denial(PPCContext& ctx, uint8_t* base, uint32_t ped, Rule rule, bool entering) {
  if (Global(kCheatsOff) == 1 || (entering && EnteringBlocked(ctx, base, ped))) return "CHEAT_NOT_NOW";
  const Rules rules = RulesNow(ctx, base, entering);
  const int32_t type = Global(kMissionType);
  switch (rule) {
    case Rule::kTeleport:
      return rules.Player(17);
    case Rule::kInvincible:
      return rules.Player(15);
    case Rule::kMoney:
      return (rules.blocks >> kAllCheats) & 1 ? "CHEAT_NOT_NOW" : rules.Player(-1);
    case Rule::kCharacter:
      if (const char* why = rules.Player(-1)) return why;
      return ((rules.blocks >> kAllCheats) | (rules.blocks >> kPlayerCheats)) & 1 || MissionComing() || SaveComing() ||
                     WheelBlocked(ctx, base, ped)
                 ? "CHEAT_NOT_NOW"
                 : nullptr;
    case Rule::kAmmo:
      return rules.World(4, false);
    case Rule::kWanted:
      return rules.World(9, false);
    case Rule::kWorld:
      return rules.World(5, false);
    case Rule::kRepair:
      return rules.World(6, type == 8 || type == 9);
    case Rule::kVehicle:
      return rules.World(20, type == 8 || ScriptRunning(ctx, base, "barry1") || ScriptRunning(ctx, base, "tennis"));
  }
  return nullptr;
}

const char* CodeDenial(PPCContext& ctx, uint8_t* base, uint32_t ped, const Code& code) {
  if (Global(kCheatsOff) == 1 || EnteringBlocked(ctx, base, ped)) return "CHEAT_NOT_NOW";
  const Rules rules = RulesNow(ctx, base, true);
  if (code.block < 11 || code.block > 18) return rules.World(code.block, false);
  const bool other_slow_motion =
      code.block == 16 && std::any_of(std::begin(kCodes), std::end(kCodes), [&](const Code& other) {
        return other.block == 16 && other.on != code.on && (Global(kCodesOn) >> other.on) & 1;
      });
  if (const char* why = rules.Player(code.block)) return why;
  return other_slow_motion ? "CHEAT_NOT_NOW" : nullptr;
}

Refusal RefusalOf(const char* why) {
  if (!why) return Refusal::kNone;
  const std::string_view label = why;
  return label == "CHEAT_MISSION_DENIED" ? Refusal::kMission
         : label == "CHEAT_PHONE_DENIED" ? Refusal::kPhone
                                         : Refusal::kNotNow;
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

void SayOffOnline(PPCContext& ctx, uint8_t* base) {
  Call(ctx, base, kBeginTextCommandThefeedPost, {Text(ctx, base, 400, "STRING")});
  Call(ctx, base, kAddTextComponentSubstringPlayerName,
       {Text(ctx, base, 408, In(blur::GameMenuLanguageRow(), kOffOnline))});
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
  else if (cmd == "character") rule = Rule::kCharacter;
  else if (cmd == "weather" || cmd == "weathergame" || cmd == "hour" || (cmd == "freezetime" && turning_on))
    rule = Rule::kWorld;
  else return false;
  return true;
}

const char* LineDenial(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line) {
  std::istringstream in(line);
  std::string cmd;
  int value = 1;
  in >> cmd;
  const bool turning_on = !(in >> value) || value != 0;
  Rule rule;
  return RuleOf(cmd, turning_on, rule) ? Denial(ctx, base, ped, rule, true) : nullptr;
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

uint32_t Marker(PPCContext& ctx, uint8_t* base) {
  const uint32_t blip = Call(ctx, base, kGetFirstBlipInfoId, {Call(ctx, base, kGetWaypointBlipEnumId, {})});
  return blip && (Call(ctx, base, kDoesBlipExist, {blip}) & 0xFF) ? blip : 0;
}

void StartWaypoint(PPCContext& ctx, uint8_t* base) {
  const uint32_t blip = Marker(ctx, base);
  if (!blip) {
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

int HeroOf(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  constexpr std::string_view kHeroes[] = {"player_zero", "player_one", "player_two"};
  for (size_t hero = 0; hero < std::size(kHeroes); ++hero)
    if (Call(ctx, base, kIsPedModel, {ped, Joaat(kHeroes[hero])}) & 0xFF) return int(hero);
  return -1;
}

bool PersistentScript(PPCContext& ctx, uint8_t* base) {
  const uint32_t script = Call(ctx, base, kGetHashOfThisScriptName, {});
  return script == Joaat("main") || script == Joaat("main_persistent");
}

int32_t Seat(PPCContext& ctx, uint8_t* base, uint32_t ped, uint32_t& vehicle) {
  vehicle = 0;
  if (!(Call(ctx, base, kIsPedInAnyVehicle, {ped, 0}) & 0xFF)) return 0;
  vehicle = Call(ctx, base, kGetVehiclePedIsIn, {ped, 0});
  for (int32_t seat = -1; seat < kSeats; ++seat)
    if (Call(ctx, base, kGetPedInVehicleSeat, {vehicle, uint32_t(seat)}) == ped) return seat;
  vehicle = 0;
  return 0;
}

void Hide(PPCContext& ctx, uint8_t* base, uint32_t ped, bool hidden) {
  Call(ctx, base, kSetEntityVisible, {ped, uint32_t(!hidden)});
  Call(ctx, base, kSetEntityCollision, {ped, uint32_t(!hidden), 0});
  Call(ctx, base, kFreezeEntityPosition, {ped, uint32_t(hidden)});
  Call(ctx, base, kSetEntityInvincible, {ped, uint32_t(hidden)});
  Call(ctx, base, kSetBlockingOfNonTemporaryEvents, {ped, uint32_t(hidden)});
}

void DeletePed(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  Call(ctx, base, kSetEntityAsMissionEntity, {ped, 1, 1});
  const uint32_t handle = Scratch(ctx);
  Store32(base, handle, ped);
  Call(ctx, base, kDeletePed, {handle});
}

void GiveWeaponOf(PPCContext& ctx, uint8_t* base, uint32_t from, uint32_t to, uint32_t weapon) {
  Call(ctx, base, kGiveWeaponToPed, {to, weapon, Call(ctx, base, kGetAmmoInPedWeapon, {from, weapon}), 0, 0});
  const auto parts = std::find_if(std::begin(kWeaponParts), std::end(kWeaponParts),
                                  [&](const WeaponParts& p) { return Joaat(p.weapon) == weapon; });
  if (parts != std::end(kWeaponParts))
    for (std::string_view component : parts->components)
      if (!component.empty() && (Call(ctx, base, kHasPedGotWeaponComponent, {from, weapon, Joaat(component)}) & 0xFF))
        Call(ctx, base, kGiveWeaponComponentToPed, {to, weapon, Joaat(component)});
  Call(ctx, base, kSetPedWeaponTintIndex, {to, weapon, Call(ctx, base, kGetPedWeaponTintIndex, {from, weapon})});
  const uint32_t clip = Scratch(ctx);
  Store32(base, clip, 0);
  if (Call(ctx, base, kGetAmmoInClip, {from, weapon, clip}) & 0xFF)
    Call(ctx, base, kSetAmmoInClip, {to, weapon, Load32(base, clip)});
}

void CopyLoadout(PPCContext& ctx, uint8_t* base, uint32_t from, uint32_t to) {
  Call(ctx, base, kSetPedArmour, {to, Call(ctx, base, kGetPedArmour, {from})});
  for (std::string_view slot : kWeaponSlots) {
    const uint32_t weapon = Call(ctx, base, kGetPedWeapontypeInSlot, {from, Joaat(slot)});
    if (weapon && weapon != Joaat("WEAPON_UNARMED") && weapon != Joaat("OBJECT")) GiveWeaponOf(ctx, base, from, to, weapon);
  }
  if (!g_dlc_weapon_data) g_dlc_weapon_data = rex::system::kernel_memory()->SystemHeapAlloc(kDlcWeaponDataSize);
  const uint32_t count = Call(ctx, base, kGetNumDlcWeapons, {});
  for (uint32_t i = 0; i < count; ++i) {
    if (!(Call(ctx, base, kGetDlcWeaponData, {i, g_dlc_weapon_data}) & 0xFF)) continue;
    const uint32_t weapon = Load32(base, g_dlc_weapon_data + 4);
    if (Call(ctx, base, kHasPedGotWeapon, {from, weapon, 0}) & 0xFF) GiveWeaponOf(ctx, base, from, to, weapon);
  }
  Call(ctx, base, kSetCurrentPedWeapon, {to, Call(ctx, base, kGetSelectedPedWeapon, {from}), 1});
}

void RequestCharacter(PPCContext& ctx, uint8_t* base, const std::string& name) {
  Character& c = g_character;
  const uint32_t model = Joaat(name);
  if (!(Call(ctx, base, kIsModelInCdimage, {model}) & 0xFF)) {
    REXLOG_WARN("[cheats] character {}: not in the game's data", name);
    return;
  }
  if (c.want && c.want != model) Call(ctx, base, kSetModelAsNoLongerNeeded, {c.want});
  c.want = model;
  c.want_name = name;
  c.until = Clock::now() + std::chrono::seconds(15);
  Call(ctx, base, kRequestModel, {model});
  REXLOG_INFO("[cheats] character {}: requested", name);
}

void Wear(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  Character& c = g_character;
  if (!c.hero && HeroOf(ctx, base, ped) < 0) {
    REXLOG_INFO("[cheats] character: the player is none of the three");
    Call(ctx, base, kSetModelAsNoLongerNeeded, {c.want});
    c.want = 0;
    return;
  }
  uint32_t xyz[3], vehicle = 0;
  Call(ctx, base, kGetEntityCoords, {ped, 1}, xyz);
  const int32_t seat = Seat(ctx, base, ped, vehicle);
  const uint32_t next = Call(ctx, base, kCreatePed, {kCreatedPedType, c.want, xyz[0], xyz[1], xyz[2],
                                                     Call(ctx, base, kGetEntityHeading, {ped}), 0, 0});
  Call(ctx, base, kSetModelAsNoLongerNeeded, {c.want});
  const uint32_t model = std::exchange(c.want, 0);
  if (!next) {
    REXLOG_WARN("[cheats] character {:08X}: the game made no ped", model);
    return;
  }
  CopyLoadout(ctx, base, ped, next);
  Call(ctx, base, kChangePlayerPed, {Call(ctx, base, kPlayerId, {}), next, 0, 0});
  if (c.hero) {
    DeletePed(ctx, base, ped);
  } else {
    c.hero = ped;
    Call(ctx, base, kSetEntityAsMissionEntity, {ped, 1, 1});
    Call(ctx, base, kClearPedTasksImmediately, {ped});
    Hide(ctx, base, ped, true);
  }
  if (vehicle) Call(ctx, base, kSetPedIntoVehicle, {next, vehicle, uint32_t(seat)});
  c.ped = next;
  c.name = c.want_name;
  REXLOG_INFO("[cheats] character {:08X} on: ped {:08X}, the hero {:08X} kept{}", model, next, c.hero,
              vehicle ? " (seat moved)" : "");
}

void ReturnHero(PPCContext& ctx, uint8_t* base, std::string_view why, bool dying) {
  Character& c = g_character;
  if (!(Call(ctx, base, kDoesEntityExist, {c.hero}) & 0xFF)) {
    Store32(base, GlobalAddress(kHeroWatch), 1);
    REXLOG_WARN("[cheats] hero ({}): the kept hero is gone, the game brings its own back", why);
    c = {};
    return;
  }
  uint32_t xyz[3], vehicle = 0;
  Call(ctx, base, kGetEntityCoords, {c.ped, 1}, xyz);
  const int32_t seat = Seat(ctx, base, c.ped, vehicle);
  Hide(ctx, base, c.hero, false);
  Call(ctx, base, kSetEntityCoordsNoOffset, {c.hero, xyz[0], xyz[1], xyz[2], 0, 0, 0});
  Call(ctx, base, kSetEntityHeading, {c.hero, Call(ctx, base, kGetEntityHeading, {c.ped})});
  Call(ctx, base, kChangePlayerPed, {Call(ctx, base, kPlayerId, {}), c.hero, 0, 0});
  DeletePed(ctx, base, c.ped);
  if (vehicle) Call(ctx, base, kSetPedIntoVehicle, {c.hero, vehicle, uint32_t(seat)});
  if (dying) Call(ctx, base, kSetEntityHealth, {c.hero, 0});
  REXLOG_INFO("[cheats] hero {:08X} back ({}){}", c.hero, why, dying ? ", dies in its place" : "");
  c = {};
}

void RequestHero(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  Character& c = g_character;
  if (c.want) {
    Call(ctx, base, kSetModelAsNoLongerNeeded, {c.want});
    c.want = 0;
  }
  if (c.ped) {
    ReturnHero(ctx, base, "menu", false);
  } else if (HeroOf(ctx, base, ped) < 0) {
    Store32(base, GlobalAddress(kHeroWatch), 1);
    REXLOG_INFO("[cheats] hero: the player is none of the three, the game brings its own back");
  } else {
    REXLOG_INFO("[cheats] hero: already on");
  }
}

void TickCharacter(PPCContext& ctx, uint8_t* base, uint32_t ped, Clock::time_point now) {
  Character& c = g_character;
  if (c.ped && ped != c.ped) {
    REXLOG_INFO("[cheats] character: the game changed the player to {:08X}, the kept hero {:08X} goes", ped, c.hero);
    if (Call(ctx, base, kDoesEntityExist, {c.hero}) & 0xFF) DeletePed(ctx, base, c.hero);
    c = {};
  }
  if (c.ped) {
    const bool wheel = (Call(ctx, base, kIsControlPressed, {0, kCharacterWheel}) & 0xFF) ||
                       (Call(ctx, base, kIsDisabledControlPressed, {0, kCharacterWheel}) & 0xFF);
    if (!wheel)
      c.wheel = {};
    else if (c.wheel == Clock::time_point{})
      c.wheel = now;
    if (Call(ctx, base, kIsPedInjured, {ped}) & 0xFF)
      ReturnHero(ctx, base, "death", true);
    else if (Call(ctx, base, kIsPlayerBeingArrested, {Call(ctx, base, kPlayerId, {}), 1}) & 0xFF)
      ReturnHero(ctx, base, "arrest", false);
    else if (online::Now())
      ReturnHero(ctx, base, "GTA Online", false);
    else if (MissionComing())
      ReturnHero(ctx, base, "a mission is coming", false);
    else if (SaveComing())
      ReturnHero(ctx, base, "a save is coming", false);
    else if (WheelOff())
      ReturnHero(ctx, base, "the game turned the character wheel off", false);
    else if (wheel && now - c.wheel >= std::chrono::milliseconds(200))
      ReturnHero(ctx, base, "the character wheel", false);
    if (!c.ped) return;
  }
  if (!c.want) return;
  const bool loaded = Call(ctx, base, kHasModelLoaded, {c.want}) & 0xFF;
  const bool allowed = loaded && !WheelBlocked(ctx, base, ped) && !MissionComing() && !SaveComing();
  g_wear_ready = allowed;
  if (now < c.until) {
    if (!loaded) Call(ctx, base, kRequestModel, {c.want});
    return;
  }
  REXLOG_WARN("[cheats] character {:08X}: {}", c.want,
              !loaded ? "not loaded in time" : allowed ? "no main script call in time" : "not allowed in time");
  g_wear_ready = false;
  Call(ctx, base, kSetModelAsNoLongerNeeded, {c.want});
  c.want = 0;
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
  if (const char* why = online::Now() ? "GTA Online" : Denial(ctx, base, ped, rule, false)) {
    toggle.on = false;
    set(false);
    if (!online::Now()) Notify(ctx, base, why);
    REXLOG_INFO("[cheats] {} ended by the game's cheat rules ({})", name, why);
    return;
  }
  set(true);
}

void TickToggles(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  if (!g_god.on && !g_ammo.on && !g_never_wanted.on && !g_freeze.on) return;
  if (online::Now()) SayOffOnline(ctx, base);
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

void DropRequests(PPCContext& ctx, uint8_t* base) {
  for (uint32_t* model : {&g_vehicle.model, &g_character.want})
    if (*model) Call(ctx, base, kSetModelAsNoLongerNeeded, {std::exchange(*model, 0)});
  g_waypoint.active = false;
  g_wear_ready = false;
  if (!std::exchange(g_weather, {}).empty()) Call(ctx, base, kClearWeatherTypePersist, {});
}

void StopCodes(uint8_t* base) {
  const uint32_t at = GlobalAddress(kCheatBlocks);
  const uint32_t blocks = Load32(base, at);
  if ((blocks >> kAllCheats) & 1) return;
  Store32(base, at, blocks | 1u << kAllCheats);
  g_codes_stop = Clock::now() + std::chrono::milliseconds(500);
}

void TickCodesStop(uint8_t* base, Clock::time_point now) {
  if (g_codes_stop == Clock::time_point{} || now < g_codes_stop) return;
  const uint32_t at = GlobalAddress(kCheatBlocks);
  Store32(base, at, Load32(base, at) & ~(1u << kAllCheats));
  g_codes_stop = {};
  REXLOG_INFO("[cheats] codes stopped: {:08X} left on", uint32_t(Global(kCodesOn)));
}

void TurnOff(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  for (const std::string toggle : {"god", "ammo", "neverwanted", "freezetime"})
    if (ToggleOn(toggle)) Run(ctx, base, ped, toggle + " 0");
  if (!g_weather.empty()) Run(ctx, base, ped, "weathergame");
  if (g_character.want || g_character.ped) RequestHero(ctx, base, ped);
  StopCodes(base);
  REXLOG_INFO("[cheats] everything off");
}

std::map<std::string, Refusal, std::less<>> Refusals(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  std::map<std::string, Refusal, std::less<>> refusals;
  for (const std::string command : {"waypoint", "go", "god", "ammo", "neverwanted", "wanted", "spawn", "car", "repair",
                                    "money", "weather", "hour", "freezetime", "character"}) {
    Rule rule;
    if (RuleOf(command, true, rule)) refusals[command] = RefusalOf(Denial(ctx, base, ped, rule, true));
  }
  for (const Code& code : kCodes) refusals[std::string(code.name)] = RefusalOf(CodeDenial(ctx, base, ped, code));
  if (menu::PauseMenuOpen(base)) std::erase_if(refusals, [](const auto& refusal) { return refusal.second != Refusal::kMission; });
  return refusals;
}

void TickWeather(PPCContext& ctx, uint8_t* base) {
  if (g_weather.empty() || Call(ctx, base, kGetNextWeatherTypeHashName, {}) == Joaat(g_weather)) return;
  REXLOG_INFO("[cheats] weather {}: the game set its own", g_weather);
  g_weather.clear();
}

void Publish(PPCContext& ctx, uint8_t* base, uint32_t ped, Clock::time_point now) {
  if (!rex::ui::GameInputBlocked()) return;
  State state;
  state.at = now;
  state.stars = int(Call(ctx, base, kGetPlayerWantedLevel, {Call(ctx, base, kPlayerId, {})}));
  state.hour = int(Call(ctx, base, kGetClockHours, {}));
  state.minute = int(Call(ctx, base, kGetClockMinutes, {}));
  state.hero = HeroOf(ctx, base, ped);
  state.marker = Marker(ctx, base) != 0;
  state.in_vehicle = Call(ctx, base, kIsPedInAnyVehicle, {ped, 0}) & 0xFF;
  state.achievements_off = Global(kCodesUsed) != 0;
  state.paused = menu::PauseMenuOpen(base);
  state.codes = uint32_t(Global(kCodesOn));
  state.weather = g_weather;
  state.character = g_character.name;
  state.refusals = Refusals(ctx, base, ped);
  std::lock_guard lock(g_state_mutex);
  g_state = std::move(state);
}

}  // namespace

void MarkCheat(PPCContext& ctx, uint8_t* base) { Call(ctx, base, kStatSetCheatIsActive, {}); }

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
  } else if (cmd == "character") {
    std::string name;
    in >> name;
    RequestCharacter(ctx, base, name);
    MarkCheat(ctx, base);
  } else if (cmd == "hero") {
    RequestHero(ctx, base, ped);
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
  } else if (cmd == "weather") {
    std::string name;
    in >> name;
    Call(ctx, base, kSetWeatherTypeNowPersist, {Text(ctx, base, 400, name)});
    g_weather = name;
    REXLOG_INFO("[cheats] weather {}", name);
  } else if (cmd == "weathergame") {
    g_weather.clear();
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
  } else if (cmd == "off") {
    TurnOff(ctx, base, ped);
  } else {
    return false;
  }
  return true;
}

void Tick(PPCContext& ctx, uint8_t* base, uint32_t ped, Clock::time_point now) {
  g_last_tick = now;
  if (online::Now()) DropRequests(ctx, base);
  TickVehicle(ctx, base, ped, now);
  TickCharacter(ctx, base, ped, now);
  TickWaypoint(ctx, base, ped, now);
  TickToggles(ctx, base, ped);
  TickCodeCheck(base, now);
  TickCodesStop(base, now);
  TickWeather(ctx, base);
  Publish(ctx, base, ped, now);
}

bool Busy() { return g_vehicle.model || g_waypoint.active || g_character.want; }

bool WearReady() { return g_wear_ready; }

void TickWear(PPCContext& ctx, uint8_t* base, uint32_t ped) {
  if (!g_wear_ready || !g_character.want || !PersistentScript(ctx, base)) return;
  g_wear_ready = false;
  Wear(ctx, base, ped);
}

bool BetweenMissions(PPCContext& ctx, uint8_t* base) {
  const int32_t state = Global(kGameState);
  const auto busy = [&](gtav::script::Handler native) { return (Call(ctx, base, native, {}) & 0xFF) != 0; };
  return state >= 10 && state <= 13 && Global(kMissionType) == kNoMission && !MissionComing() && !SaveComing() &&
         ScriptRunning(ctx, base, "main") && !busy(kNetworkIsGameInProgress) && !busy(kIsCutscenePlaying) &&
         !busy(kIsPlayerSwitchInProgress) && !busy(kIsAutoSaveInProgress) && !busy(kIsMemoryCardInUse);
}

uint32_t GlobalAddress(uint32_t index) { return Guest32(kScriptGlobals + 4 * (index >> 18)) + 4 * (index & 0x3FFFF); }

bool OffOnline(PPCContext& ctx, uint8_t* base, const std::string& line) {
  const std::string_view cmd = std::string_view(line).substr(0, line.find(' '));
  if (!online::Now() || std::find(std::begin(kCommands), std::end(kCommands), cmd) == std::end(kCommands)) return false;
  SayOffOnline(ctx, base);
  REXLOG_INFO("[cheats] {}: off in GTA Online", line);
  return true;
}

bool Refused(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line) {
  if (OffOnline(ctx, base, line)) return true;
  const char* why = LineDenial(ctx, base, ped, line);
  if (!why) return false;
  Notify(ctx, base, why);
  REXLOG_INFO("[cheats] {}: refused by the game's cheat rules ({})", line, why);
  return true;
}

bool Waits(PPCContext& ctx, uint8_t* base, uint32_t ped, const std::string& line, Clock::time_point now) {
  if (menu::PauseMenuOpen(base) || now - g_last_tick > std::chrono::seconds(1)) {
    g_wait_until = now + std::chrono::seconds(10);
    return true;
  }
  return now < g_wait_until && (EnteringBlocked(ctx, base, ped) ||
                                RefusalOf(LineDenial(ctx, base, ped, line)) == Refusal::kNotNow);
}

bool ToggleOn(std::string_view command) {
  if (command == "god") return g_god.on;
  if (command == "ammo") return g_ammo.on;
  if (command == "neverwanted") return g_never_wanted.on;
  if (command == "freezetime") return g_freeze.on;
  return false;
}

bool CodeOn(const State& state, std::string_view name) {
  const auto code = std::find_if(std::begin(kCodes), std::end(kCodes), [&](const Code& c) { return c.name == name; });
  return code != std::end(kCodes) && code->on != kNoBit && (state.codes >> code->on) & 1;
}

int ThingsOn(const State& state) {
  const auto count = [](auto&& range, auto&& on) { return int(std::count_if(std::begin(range), std::end(range), on)); };
  constexpr std::string_view kToggles[] = {"god", "ammo", "neverwanted", "freezetime"};
  return count(kToggles, ToggleOn) + count(kCodes, [&](const Code& code) { return CodeOn(state, code.name); }) +
         !state.weather.empty() + !state.character.empty();
}

State Now() {
  std::lock_guard lock(g_state_mutex);
  return g_state;
}

void SetPlayerInvincible(PPCContext& ctx, uint8_t* base, bool on) {
  Call(ctx, base, kSetPlayerInvincible, {Call(ctx, base, kPlayerId, {}), uint32_t(on)});
}

}  // namespace gtav::cheats
