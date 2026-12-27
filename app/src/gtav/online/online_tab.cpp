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
constexpr uint32_t kWarning = At(0x0C83320), kJustPressed = At(0x0CE3FF0);
constexpr uint32_t kFrontendReady = At(0x0C83828), kPlayerPedId = At(0x0CE9CA8);
constexpr uint32_t kGlobalBlock = ~0x3FFFFu;
constexpr uint32_t kTabRuns = 1312385, kTransitionState = 1315299;
constexpr uint32_t kFrontend = 2, kAccept = 177, kCancel = 178, kOkButton = 2;
constexpr uint32_t kNotStarted = 0, kOver = 66;
constexpr auto kNetworkFor = std::chrono::seconds(60);
constexpr auto kRowsRestAfterWindow = std::chrono::milliseconds(300);

struct Tab {
  PPCFunc* activate_context = nullptr;
  PPCFunc* warning = nullptr;
  PPCFunc* just_pressed = nullptr;
  PPCFunc* frontend_ready = nullptr;
  PPCFunc* player_ped_id = nullptr;
  const char* title = nullptr;
  Clock::time_point network_until{}, window_closed{};
  uint32_t transition_before = 0;
};

Tab g;

uint32_t Global(uint8_t* base, uint32_t index) {
  return gtav::cheats::GlobalAddress(index & kGlobalBlock) ? Get(Host(base, gtav::cheats::GlobalAddress(index))) : 0;
}

void ActivateContext(PPCContext& ctx, uint8_t* base) {
  const uint32_t row = Get(Host(base, Get(Host(base, ctx.r3.u32 + 8))));
  if (row != gtav::menu::kJoinByCodeRow && row != gtav::menu::kInviteFriendRow) return g.activate_context(ctx, base);
  if (g.title || Clock::now() - g.window_closed < kRowsRestAfterWindow) return;
  REXLOG_INFO("[online] the pause menu's row {}", row);
  row == gtav::menu::kJoinByCodeRow ? gtav::online::AskForCode() : gtav::online::ShowInvitation();
}

void FrontendReady(PPCContext& ctx, uint8_t* base) {
  g.frontend_ready(ctx, base);
  Call(ctx, base, g.player_ped_id, {});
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
  if (!Call(ctx, base, g.just_pressed, {kFrontend, kAccept}) && !Call(ctx, base, g.just_pressed, {kFrontend, kCancel}))
    return;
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
}

void InstallTab() {
  g.activate_context = Native(kActivateContext, &ActivateContext);
  Native(kSigninWindow, &SigninWindow);
  g.warning = Native(kWarning);
  g.just_pressed = Native(kJustPressed);
  g.player_ped_id = Native(kPlayerPedId);
  g.frontend_ready = Native(kFrontendReady, &FrontendReady);
}

void TickTab(PPCContext& ctx, uint8_t* base, bool on) {
  const auto now = Clock::now();
  if (Global(base, kTabRuns)) g.network_until = now + kNetworkFor;
  const bool shown = now < g.network_until;
  ShowNetwork(shown);
  const uint32_t transition = Global(base, kTransitionState);
  if (on || !shown || transition == g.transition_before || transition == kNotStarted || transition == kOver)
    g.transition_before = transition;
  else
    FollowGame();
  if (g.title) KeepWindow(ctx, base);
}

}  // namespace gtav::online
