#include "online_test.h"

#include "../gtav_guest.h"
#include "../gtav_quit.h"

#include <rex/cvar.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/windowed_app_context.h>

#include <cstdint>

REXCVAR_DEFINE_INT32(gtav_online_press, 0, "GTAV",
                     "Test hook: the scripts see this control released for one frame, then the setting goes back to 0; -1 quits the game");

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFrameCount = At(0x1DDDBEC);
constexpr uint32_t kJustReleased = At(0x0CE4038);

PPCFunc* g_just_released = nullptr;
uint32_t g_control = 0;
uint32_t g_frame = 0;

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
}

}  // namespace gtav::online
