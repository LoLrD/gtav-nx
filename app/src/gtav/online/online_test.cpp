#include "online_test.h"

#include "../gtav_guest.h"
#include "../gtav_quit.h"
#include "../gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/windowed_app_context.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

REXCVAR_DEFINE_INT32(gtav_online_press, 0, "GTAV",
                     "Test hook: the scripts see this control released for one frame, then the setting goes back to 0; -1 quits the game");

REXCVAR_DEFINE_STRING(gtav_online_pad, "", "GTAV",
                      "Test hook: a pad button held for 200 ms, or for as long as '@ms' says (A B X Y UP DOWN LEFT "
                      "RIGHT START BACK LB RB), then the setting goes back to empty; needs input_script for a pad");

REXCVAR_DEFINE_STRING(gtav_online_car, "", "GTAV",
                      "Test hook: a car of this model appears for both players with this one at the wheel, then the "
                      "setting goes back to empty");

namespace rex::kernel::xam {
extern void (*g_after_input_state)(uint32_t user, void* state);
}

namespace {

using namespace gtav::guest;
using Clock = std::chrono::steady_clock;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFrameCount = At(0x1DDDBEC);
constexpr uint32_t kJustReleased = At(0x0CE4038);
constexpr uint32_t kPlayerPed = At(0x0CE9CA8), kCoords = At(0x0C9ADD8), kRequestModel = At(0x0CF0CC0);
constexpr uint32_t kScriptName = At(0x0CEBF48);
constexpr uint32_t kModelLoaded = At(0x0CF0A90), kCreateVehicle = At(0x0D5CBC8), kIntoVehicle = At(0x0D0C3D8);

PPCFunc* g_just_released = nullptr;
uint32_t g_control = 0;
uint32_t g_frame = 0;
uint16_t g_pad = 0;
Clock::time_point g_pad_until{};
uint32_t g_pad_changes = 0;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

void JustReleased(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  const uint32_t control = Word(base, Word(base, call + 8) + 4);
  g_just_released(ctx, base);
  if (!g_control || control != g_control || Word(base, kFrameCount) != g_frame) return;
  const uint32_t result = Word(base, call);
  Put(Host(base, result), 1);
  Mark(base, result, 4);
}

void PressPad(uint32_t user, void* state) {
  static const std::map<std::string, uint16_t> kButtons = {
      {"UP", 0x0001},   {"DOWN", 0x0002}, {"LEFT", 0x0004}, {"RIGHT", 0x0008}, {"START", 0x0010}, {"BACK", 0x0020},
      {"LB", 0x0100},   {"RB", 0x0200},   {"A", 0x1000},    {"B", 0x2000},     {"X", 0x4000},     {"Y", 0x8000}};
  if (user) return;
  const auto now = Clock::now();
  if (const std::string wanted = REXCVAR_GET(gtav_online_pad); !wanted.empty()) {
    REXCVAR_SET(gtav_online_pad, std::string());
    const size_t at = wanted.find('@');
    g_pad = kButtons.at(wanted.substr(0, at));
    g_pad_until = now + std::chrono::milliseconds(at == std::string::npos ? 200 : std::stoi(wanted.substr(at + 1)));
    ++g_pad_changes;
  } else if (g_pad && now >= g_pad_until) {
    g_pad = 0;
    ++g_pad_changes;
  }
  auto* pad = static_cast<rex::input::X_INPUT_STATE*>(state);
  pad->packet_number = pad->packet_number + g_pad_changes;
  pad->gamepad.buttons = pad->gamepad.buttons | g_pad;
}

uint32_t Native(PPCContext& ctx, uint8_t* base, uint32_t address, std::initializer_list<uint32_t> args,
                uint32_t* vector = nullptr) {
  return gtav::script::Call(ctx, base, rex::system::kernel_state()->function_dispatcher()->GetFunction(address), args,
                            vector);
}

void Quit() {
  REXCVAR_SET(gtav_online_press, 0);
  if (auto* app = rex::Runtime::instance()->app_context()) app->CallInUIThread([] { gtav::QuitNow(); });
}

}  // namespace

namespace gtav::online {

void TakePress(uint8_t* base) {
  const uint32_t frame = Word(base, kFrameCount);
  if (g_control && int32_t(frame - g_frame) > 0) g_control = 0;
  const int32_t wanted = REXCVAR_GET(gtav_online_press);
  if (!wanted || g_control) return;
  if (wanted < 0) return Quit();
  g_control = uint32_t(wanted);
  g_frame = frame + 1;
  REXCVAR_SET(gtav_online_press, 0);
}

void TakeCar(PPCContext& ctx, uint8_t* base) {
  const std::string name = REXCVAR_GET(gtav_online_car);
  if (name.empty()) return;
  if (std::string_view(reinterpret_cast<const char*>(Host(base, Native(ctx, base, kScriptName, {})))) != "freemode") return;
  const uint32_t model = gtav::script::Joaat(name);
  Native(ctx, base, kRequestModel, {model});
  if (!Native(ctx, base, kModelLoaded, {model})) return;
  const uint32_t ped = Native(ctx, base, kPlayerPed, {});
  uint32_t at[3];
  Native(ctx, base, kCoords, {ped, 1}, at);
  const uint32_t car = Native(ctx, base, kCreateVehicle, {model, at[0], at[1], at[2], 0, 1, 1});
  if (!car) return;
  REXCVAR_SET(gtav_online_car, std::string());
  Native(ctx, base, kIntoVehicle, {ped, car, uint32_t(-1)});
  REXLOG_INFO("[online] test car {}: {:08X}", name, car);
}

void InstallTest() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_just_released = dispatcher->GetFunction(kJustReleased);
  dispatcher->SetFunction(kJustReleased, &JustReleased);
  rex::kernel::xam::g_after_input_state = &PressPad;
}

}  // namespace gtav::online
