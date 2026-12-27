#include "online_tab.h"

#include "../gtav_cheats.h"
#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "../menu/game_menu.h"
#include "../menu/online_rows.h"
#include "online.h"

#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <chrono>
#include <cstring>

namespace {

using namespace gtav::guest;
using gtav::script::Call;
using Clock = std::chrono::steady_clock;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kActivateContext = At(0x0C836E0), kSigninWindow = At(0x0CE9FD8);
constexpr uint32_t kWarning = At(0x0C83320), kPressed = At(0x0CE3F60), kJustReleased = At(0x0CE4038);
constexpr uint32_t kFrontendReady = At(0x0C83828), kRequestScript = At(0x0D28BB8);
constexpr uint32_t kEventAtIndex = At(0x0D13A40), kEventData = At(0x0D13AB8);
constexpr uint32_t kSigninStateChanged = 168;
constexpr uint32_t kGlobalBlock = ~0x3FFFFu;
constexpr uint32_t kTabRuns = 1312385;
constexpr const char* kTransitionScript = "MainTransition";
constexpr uint32_t kFrontend = 2, kAccept = 177, kCancel = 178, kOkButton = 2;
constexpr auto kNetworkFor = std::chrono::seconds(60);
constexpr auto kSigninWithin = std::chrono::seconds(3);
constexpr auto kRowsRestAfterWindow = std::chrono::milliseconds(300);

struct Tab {
  PPCFunc* activate_context = nullptr;
  PPCFunc* warning = nullptr;
  PPCFunc* pressed = nullptr;
  PPCFunc* just_released = nullptr;
  PPCFunc* frontend_ready = nullptr;
  PPCFunc* request_script = nullptr;
  PPCFunc* event_at_index = nullptr;
  PPCFunc* event_data = nullptr;
  const char* title = nullptr;
  bool buttons_free = false, tab_runs = false;
  Clock::time_point network_until{}, window_closed{}, tab_opened{};
};

Tab g;

uint32_t Global(uint8_t* base, uint32_t index) {
  return gtav::cheats::GlobalAddress(index & kGlobalBlock) ? Get(Host(base, gtav::cheats::GlobalAddress(index))) : 0;
}

void Answer(uint8_t* base, uint32_t call, uint32_t value) {
  const uint32_t answer = Get(Host(base, call));
  Put(Host(base, answer), value);
  Mark(base, answer, 4);
}

void ActivateContext(PPCContext& ctx, uint8_t* base) {
  const uint32_t row = Get(Host(base, Get(Host(base, ctx.r3.u32 + 8))));
  if (row != gtav::menu::kJoinByCodeRow && row != gtav::menu::kInviteFriendRow) return g.activate_context(ctx, base);
  if (g.title || Clock::now() - g.window_closed < kRowsRestAfterWindow) return;
  REXLOG_INFO("[online] the pause menu's row {}", row);
  row == gtav::menu::kJoinByCodeRow ? gtav::online::AskForCode() : gtav::online::ShowInvitation();
}

void FrontendReady(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  g.frontend_ready(ctx, base);
  gtav::online::TickInPause(ctx, base);
  if (!g.tab_runs || gtav::online::MayEnter(ctx, base) || Clock::now() - g.tab_opened > kSigninWithin) return;
  Answer(base, call, 0);
}

void EventData(PPCContext& ctx, uint8_t* base) {
  const uint32_t args = Get(Host(base, ctx.r3.u32 + 8));
  if (gtav::online::Entering() &&
      Call(ctx, base, g.event_at_index, {Get(Host(base, args)), Get(Host(base, args + 4))}) == kSigninStateChanged) {
    REXLOG_INFO("[online] the sign-in event is held back during the entry");
    return Answer(base, ctx.r3.u32, 0);
  }
  g.event_data(ctx, base);
}

void RequestScript(PPCContext& ctx, uint8_t* base) {
  const uint32_t name = Get(Host(base, Get(Host(base, ctx.r3.u32 + 8))));
  if (Clock::now() < g.network_until &&
      !std::strcmp(reinterpret_cast<const char*>(Host(base, name)), kTransitionScript))
    gtav::online::FollowGame();
  g.request_script(ctx, base);
}

void SigninWindow(PPCContext&, uint8_t*) {
  REXLOG_INFO("[online] the game asks to sign in");
  g.network_until = Clock::now() + kNetworkFor;
}

void KeepWindow(PPCContext& ctx, uint8_t* base) {
  constexpr char kText[] = "GTAVNX_WINDOW";
  const uint32_t title = ((ctx.r1.u32 - 512) & ~15u) + 400, text = title + 24;
  std::strcpy(reinterpret_cast<char*>(Host(base, title)), g.title);
  std::memcpy(Host(base, text), kText, sizeof(kText));
  Call(ctx, base, g.warning, {title, text, kOkButton, 0, 0, ~0u, 0, 0, 1});
  const auto either = [&](PPCFunc* control) {
    return (Call(ctx, base, control, {kFrontend, kAccept}) | Call(ctx, base, control, {kFrontend, kCancel})) & 0xFF;
  };
  const bool released = either(g.just_released);
  if (!g.buttons_free) {
    g.buttons_free = !released && !either(g.pressed);
    return;
  }
  if (!released) return;
  g.title = nullptr;
  g.window_closed = Clock::now();
}

PPCFunc* Native(uint32_t address, PPCFunc* with = nullptr) {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  PPCFunc* const was = dispatcher->GetFunction(address);
  if (with) dispatcher->SetFunction(address, with);
  return was;
}

}  // namespace

namespace gtav::online {

void ShowWindow(const char* title, const std::string& text) {
  menu::SetWindowText(text);
  g.title = title;
  g.buttons_free = false;
}

void InstallTab() {
  g.activate_context = Native(kActivateContext, &ActivateContext);
  Native(kSigninWindow, &SigninWindow);
  g.warning = Native(kWarning);
  g.pressed = Native(kPressed);
  g.just_released = Native(kJustReleased);
  g.frontend_ready = Native(kFrontendReady, &FrontendReady);
  g.request_script = Native(kRequestScript, &RequestScript);
  g.event_at_index = Native(kEventAtIndex);
  g.event_data = Native(kEventData, &EventData);
}

void TickTab(PPCContext& ctx, uint8_t* base) {
  const auto now = Clock::now();
  const bool runs = Global(base, kTabRuns);
  if (runs && !g.tab_runs) g.tab_opened = now;
  if (runs) g.network_until = now + kNetworkFor;
  g.tab_runs = runs;
  ShowNetwork(now < g.network_until);
  if (g.title) KeepWindow(ctx, base);
}

}  // namespace gtav::online
