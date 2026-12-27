#include "online_test.h"

#include "../gtav_guest.h"
#include "../gtav_quit.h"

#include <rex/cvar.h>
#include <rex/input/input.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/windowed_app_context.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <string>

REXCVAR_DEFINE_INT32(gtav_online_press, 0, "GTAV",
                     "Test hook: the scripts see this control released for one frame, then the setting goes back to 0; -1 quits the game");

REXCVAR_DEFINE_STRING(gtav_online_pad, "", "GTAV",
                      "Test hook: a pad button held for 200 ms, or for as long as '@ms' says (A B X Y UP DOWN LEFT "
                      "RIGHT START BACK LB RB), then the setting goes back to empty; needs input_script for a pad");

namespace rex::kernel::xam {
extern void (*g_after_input_state)(uint32_t user, void* state);
}

namespace {

using namespace gtav::guest;
using Clock = std::chrono::steady_clock;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFrameCount = At(0x1DDDBEC);
constexpr uint32_t kJustReleased = At(0x0CE4038);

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

void InstallTest() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_just_released = dispatcher->GetFunction(kJustReleased);
  dispatcher->SetFunction(kJustReleased, &JustReleased);
  rex::kernel::xam::g_after_input_state = &PressPad;
}

}  // namespace gtav::online
