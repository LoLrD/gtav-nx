#include "gtav_ifruit.h"

#include "gtav_cheats.h"
#include "gtav_script_call.h"
#include "gtav_settings.h"
#include "menu/game_menu.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <iterator>
#include <optional>
#include <string_view>

REXCVAR_DEFINE_BOOL(gtav_chop_trained, false, "GTAV",
                    "Chop in the story: false as in the game without the iFruit app, true as the app left a trained dog "
                    "(happy, knows every trick, finds pickups). Kept in the save, taken between missions");
REXCVAR_DEFINE_STRING(gtav_plate, "", "GTAV",
                      "The player's own number plate in the story, up to 8 characters of A-Z, 0-9 and spaces: on the "
                      "heroes' own cars and at Los Santos Customs. Empty: as in the game. Taken between missions");
REXCVAR_DEFINE_INT32(gtav_plate_back, 0, "GTAV", "The style of gtav_plate, by the game's number of it").range(0, 4);

REX_EXTERN(__imp__sub_82C7B318);
REX_EXTERN(__imp__sub_82C896C8);
REX_EXTERN(__imp__sub_82C89738);
REX_EXTERN(__imp__sub_82C89770);
REX_EXTERN(__imp__sub_82CB2690);
REX_EXTERN(__imp__sub_82D4F3B0);
REX_EXTERN(__imp__sub_82D4F3C0);
REX_EXTERN(__imp__sub_82D4F418);

namespace gtav::ifruit {

namespace {

using gtav::cheats::GlobalAddress;
using gtav::script::Call;
using gtav::script::Load32;
using gtav::script::Store32;

constexpr auto kDoesEntityExist = __imp__sub_82C7B318;
constexpr auto kDisplayOnscreenKeyboard = __imp__sub_82C896C8;
constexpr auto kUpdateOnscreenKeyboard = __imp__sub_82C89738;
constexpr auto kGetOnscreenKeyboardResult = __imp__sub_82C89770;
constexpr auto kGetEntityModel = __imp__sub_82CB2690;
constexpr auto kSetVehicleNumberPlateText = __imp__sub_82D4F3B0;
constexpr auto kGetVehicleNumberPlateText = __imp__sub_82D4F3C0;
constexpr auto kSetVehicleNumberPlateTextIndex = __imp__sub_82D4F418;

constexpr uint32_t kApp = 107320;
constexpr uint32_t kAppHeroLists[] = {kApp, kApp + 130, kApp + 273, kApp + 277, kApp + 281, kApp + 285};
constexpr uint32_t kHappiness = kApp + 254;
constexpr uint32_t kPlateMark = kApp + 255;
constexpr uint32_t kChopMark = kApp + 256;
constexpr uint32_t kTraining = kApp + 257;
constexpr uint32_t kCollar = kApp + 258;
constexpr uint32_t kAppAnswered = kApp + 259;
constexpr uint32_t kPlateSet = kApp + 261;
constexpr uint32_t kDogAppUsed = kApp + 263;
constexpr uint32_t kPlateText = kApp + 267;
constexpr uint32_t kPlateBack = kApp + 271;
constexpr int32_t kHeroes = 3;
constexpr int32_t kCollars = 16;
constexpr float kMark = 1000.0f;

constexpr uint32_t kStoredCars = 91264;
constexpr int32_t kStoredKinds = 4;
constexpr uint32_t kOwnKinds = 2;
constexpr uint32_t kStoredKindSize = 199;
constexpr uint32_t kStoredCarSize = 66;
constexpr uint32_t kStoredBack = 23;
constexpr uint32_t kStoredText = 24;
constexpr uint32_t kOwnCars = 79620;
constexpr int32_t kOwnCarCount = 9;

constexpr size_t kPlateLength = 8;
constexpr size_t kTextSize = 16;
constexpr uint32_t kKeyboardOpen = 0, kKeyboardDone = 1;

struct OwnCar {
  uint32_t model;
  std::string_view plate;
};

constexpr OwnCar kGamePlates[] = {{gtav::script::Joaat("tailgater"), "5MDS003"},
                                  {gtav::script::Joaat("premier"), "880HS955"},
                                  {gtav::script::Joaat("bodhi2"), "BETTY 32"},
                                  {gtav::script::Joaat("buffalo2"), "FC1988"},
                                  {gtav::script::Joaat("bagger"), "FC88"}};

std::atomic<bool> g_asked{false};
bool g_keyboard = false;
const char* g_left = nullptr;

int32_t Int(const uint8_t* base, uint32_t index) { return int32_t(Load32(base, GlobalAddress(index))); }

float Float(const uint8_t* base, uint32_t index) { return std::bit_cast<float>(Int(base, index)); }

void Put(uint8_t* base, uint32_t index, uint32_t value) { Store32(base, GlobalAddress(index), value); }

void PutFloat(uint8_t* base, uint32_t index, float value) { Put(base, index, std::bit_cast<uint32_t>(value)); }

std::string Trimmed(std::string_view text) {
  const size_t first = text.find_first_not_of(' ');
  if (first == std::string_view::npos) return {};
  return std::string(text.substr(first, text.find_last_not_of(' ') + 1 - first));
}

std::string Text(const uint8_t* base, uint32_t address) {
  const char* text = reinterpret_cast<const char*>(base + address);
  return Trimmed({text, strnlen(text, kTextSize)});
}

void PutText(uint8_t* base, uint32_t index, std::string_view text) {
  uint8_t* to = base + GlobalAddress(index);
  std::memset(to, 0, kTextSize);
  std::memcpy(to, text.data(), text.size());
}

std::optional<std::string> Plate(std::string_view typed) {
  std::string plate = Trimmed(typed);
  for (char& c : plate) {
    if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    if (!(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9') && c != ' ') return std::nullopt;
  }
  if (plate.size() > kPlateLength) return std::nullopt;
  return plate;
}

const OwnCar* FindOwnCar(uint32_t model) {
  const auto* car = std::find_if(std::begin(kGamePlates), std::end(kGamePlates),
                                 [model](const OwnCar& own) { return own.model == model; });
  return car == std::end(kGamePlates) ? nullptr : car;
}

bool AppPlace(const uint8_t* base) {
  const auto flag = [base](uint32_t index) { return uint32_t(Int(base, index)) <= 1; };
  return std::all_of(std::begin(kAppHeroLists), std::end(kAppHeroLists),
                     [base](uint32_t index) { return Int(base, index) == kHeroes; }) &&
         uint32_t(Int(base, kTraining)) <= 4 && Int(base, kCollar) >= 0 && Int(base, kCollar) < kCollars &&
         uint32_t(Int(base, kPlateBack)) <= 5 && flag(kAppAnswered) && flag(kPlateSet) && flag(kDogAppUsed);
}

bool CarPlace(const uint8_t* base) {
  if (Int(base, kStoredCars) != kStoredKinds || Int(base, kOwnCars) != kOwnCarCount) return false;
  for (uint32_t kind = 0; kind < kOwnKinds; ++kind)
    if (Int(base, kStoredCars + 1 + kind * kStoredKindSize) != kHeroes) return false;
  return true;
}

void Leave(const char* why) {
  if (why == g_left) return;
  g_left = why;
  REXLOG_WARN("[ifruit] {}: the save is left as it is", why);
}

bool ChopTrained(const uint8_t* base) { return Float(base, kChopMark) >= kMark; }

bool PlateOurs(const uint8_t* base) { return Float(base, kPlateMark) >= kMark; }

bool ChopWanted(const uint8_t* base) { return REXCVAR_GET(gtav_chop_trained) != ChopTrained(base); }

bool PlateWanted(const uint8_t* base, const std::string& plate) {
  if (!PlateOurs(base)) return !plate.empty();
  return plate != Text(base, GlobalAddress(kPlateText)) || REXCVAR_GET(gtav_plate_back) != Int(base, kPlateBack);
}

void TrainChop(uint8_t* base) {
  if (Int(base, kHappiness) || Int(base, kChopMark) || Int(base, kTraining) || Int(base, kAppAnswered) ||
      Int(base, kDogAppUsed))
    return Leave("Chop already has the app's own training");
  PutFloat(base, kChopMark, kMark + float(Int(base, kCollar)));
  PutFloat(base, kHappiness, 100.0f);
  Put(base, kTraining, 4);
  Put(base, kCollar, 4);
  Put(base, kAppAnswered, 1);
  Put(base, kDogAppUsed, 1);
  REXLOG_INFO("[ifruit] Chop is trained");
}

void ForgetChop(uint8_t* base) {
  Put(base, kCollar, uint32_t(Float(base, kChopMark) - kMark));
  for (uint32_t index : {kHappiness, kChopMark, kTraining, kAppAnswered, kDogAppUsed}) Put(base, index, 0);
  REXLOG_INFO("[ifruit] Chop is as in the game");
}

uint32_t Scratch(const PPCContext& ctx, uint8_t* base, uint32_t offset, std::string_view text) {
  const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + offset;
  std::memcpy(base + at, text.data(), text.size());
  base[at + text.size()] = 0;
  return at;
}

void PlateOwnCars(PPCContext& ctx, uint8_t* base, const std::string& was, const std::string& plate, uint32_t back) {
  for (uint32_t i = 1; i <= uint32_t(kOwnCarCount); ++i) {
    const uint32_t car = Load32(base, GlobalAddress(kOwnCars + i));
    if (!(Call(ctx, base, kDoesEntityExist, {car}) & 0xFF)) continue;
    const OwnCar* own = FindOwnCar(Call(ctx, base, kGetEntityModel, {car}));
    if (!own || (plate.empty() && Text(base, Call(ctx, base, kGetVehicleNumberPlateText, {car})) != was)) continue;
    Call(ctx, base, kSetVehicleNumberPlateText,
         {car, Scratch(ctx, base, 400, plate.empty() ? own->plate : std::string_view(plate))});
    Call(ctx, base, kSetVehicleNumberPlateTextIndex, {car, back});
  }
}

void ForgetStoredPlates(uint8_t* base, const std::string& was) {
  for (uint32_t kind = 0; kind < kOwnKinds; ++kind) {
    for (uint32_t hero = 0; hero < uint32_t(kHeroes); ++hero) {
      const uint32_t stored = kStoredCars + 1 + kind * kStoredKindSize + 1 + hero * kStoredCarSize;
      const OwnCar* own = FindOwnCar(uint32_t(Int(base, stored)));
      if (!own || Text(base, GlobalAddress(stored + kStoredText)) != was) continue;
      PutText(base, stored + kStoredText, own->plate);
      Put(base, stored + kStoredBack, 0);
    }
  }
}

void ApplyPlate(PPCContext& ctx, uint8_t* base, const std::string& plate) {
  if (!PlateOurs(base) && Int(base, kPlateSet)) return Leave("the app's own number plate is there");
  if (!CarPlace(base)) return Leave("the heroes' cars are not where they should be");
  const std::string was = Text(base, GlobalAddress(kPlateText));
  const uint32_t back = plate.empty() ? 0 : uint32_t(REXCVAR_GET(gtav_plate_back));
  PutFloat(base, kPlateMark, plate.empty() ? 0.0f : kMark);
  Put(base, kPlateSet, !plate.empty());
  PutText(base, kPlateText, plate);
  Put(base, kPlateBack, back);
  if (plate.empty()) ForgetStoredPlates(base, was);
  PlateOwnCars(ctx, base, was, plate, back);
  REXLOG_INFO("[ifruit] number plate: {}", plate.empty() ? "as in the game" : plate);
}

void OpenKeyboard(PPCContext& ctx, uint8_t* base, std::string_view help, std::string_view text) {
  const uint32_t empty = Scratch(ctx, base, 368, "");
  Call(ctx, base, kDisplayOnscreenKeyboard,
       {0, Scratch(ctx, base, 376, "GTAVNX_PLATE_ASK"), Scratch(ctx, base, 400, help), Scratch(ctx, base, 424, text),
        empty, empty, empty, kPlateLength + 1});
  g_keyboard = true;
}

void TakeTyped(PPCContext& ctx, uint8_t* base, const std::string& typed) {
  const std::optional<std::string> plate = Plate(typed);
  if (!plate) return OpenKeyboard(ctx, base, "GTAVNX_PLATE_BAD", typed);
  REXCVAR_SET(gtav_plate, *plate);
  settings::Save();
  menu::ShowStoryScreen(ctx, base);
}

void TickKeyboard(PPCContext& ctx, uint8_t* base) {
  if (!g_keyboard) {
    if (g_asked.exchange(false)) OpenKeyboard(ctx, base, "GTAVNX_PLATE_HELP", OwnPlate());
    return;
  }
  const uint32_t state = Call(ctx, base, kUpdateOnscreenKeyboard, {});
  if (state == kKeyboardOpen) return;
  g_keyboard = false;
  if (state == kKeyboardDone)
    TakeTyped(ctx, base, reinterpret_cast<const char*>(base + Call(ctx, base, kGetOnscreenKeyboardResult, {})));
}

}  // namespace

std::string OwnPlate() { return Plate(REXCVAR_GET(gtav_plate)).value_or(std::string()); }

void AskPlate() {
  g_asked = true;
  REXLOG_INFO("[ifruit] number plate: the keyboard is asked for");
}

void Tick(PPCContext& ctx, uint8_t* base) {
  TickKeyboard(ctx, base);
  const std::string plate = OwnPlate();
  if (!ChopWanted(base) && !PlateWanted(base, plate)) return;
  if (!gtav::cheats::BetweenMissions(ctx, base)) return;
  if (!AppPlace(base)) return Leave("the app's numbers are not where they should be");
  if (ChopWanted(base)) REXCVAR_GET(gtav_chop_trained) ? TrainChop(base) : ForgetChop(base);
  if (PlateWanted(base, plate)) ApplyPlate(ctx, base, plate);
}

}  // namespace gtav::ifruit
