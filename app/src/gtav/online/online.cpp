#include "online.h"

#include "../gtav_cheats.h"
#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "online_clock.h"
#include "online_content.h"
#include "online_journal.h"
#include "online_log.h"
#include "online_menu.h"
#include "online_peer.h"
#include "online_same_game.h"
#include "online_saves.h"
#include "online_stats.h"
#include "online_test.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/online_play.h>
#include <rex/system/xam/user_profile.h>
#include <rex/system/xmemory.h>

#include <chrono>
#include <cstdint>
#include <string>

REXCVAR_DECLARE(bool, net_offline_sockets);
REXCVAR_DEFINE_BOOL(gtav_online, false, "GTAV",
                    "GTA Online without the publisher's services: Xbox Live and cloud answers come from the port");

REXCVAR_DEFINE_BOOL(gtav_online_test_seen, false, "GTAV", "Test hook: the game sees the network without being in GTA Online");

namespace {

using namespace gtav::guest;
using Clock = std::chrono::steady_clock;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kPlayerPedId = At(0x0CE9CA8);
constexpr uint32_t kCanAccess = At(0x0CDAE00);
constexpr uint32_t kCanEnter = At(0x0CDAEA0);
constexpr uint32_t kCloudAvailable = At(0x0CDAAB0);
constexpr uint32_t kPoliciesUpToDate = At(0x0CA26C0);
constexpr uint32_t kCloudDataCorrect = At(0x0C8B530);
constexpr uint32_t kCloudRequestsFinished = At(0x0C8B678);
constexpr uint32_t kUseOfflineContent = At(0x0CF6EE8);
constexpr uint32_t kWarning = At(0x0C83320);
constexpr uint32_t kInProgress = At(0x0CDBB10);
constexpr uint32_t kSessionActive = At(0x0CDBB28);
constexpr uint32_t kSessionStarted = At(0x0CDBB98);
constexpr uint32_t kSavePending = At(0x0CEF138);
constexpr uint32_t kPlayers = At(0x0CDDA20);

constexpr uint32_t kTransitionState = 1315299, kTransitionReason = 1315298;
constexpr uint32_t kGlobalBlock = ~0x3FFFFu;
constexpr uint32_t kSkipSaveMigration = 262145 + 6719;
constexpr uint32_t kIdleLimits = 262145 + 73, kIdleLimitCount = 4, kIdleForever = 1000000000;
constexpr uint32_t kContentFromDisk = 1572867 + 4;

constexpr uint32_t kGamerIndex = At(0x19777F0);
constexpr uint32_t kSignedOnline = At(0x1C86913);
constexpr uint32_t kTicketValid = At(0x1C85A50);
constexpr uint32_t kTunables = At(0x19FE3B8);
constexpr uint32_t kTunablesFinished = 76, kTunablesLoaded = 77;
constexpr uint32_t kCloudScripts = At(0x1A725D8);
constexpr uint32_t kCloudScriptsLoaded = 4121;
constexpr uint32_t kStore = At(0x1978AB0);
constexpr uint32_t kStoreFetching = 33, kStoreFinished = 34;
constexpr uint32_t kProfileStats = At(0x1978788);
constexpr uint32_t kProfileStatsRead = 48;
constexpr uint32_t kProfileStatGroupRead = At(0x093BD78), kProfileStatGroups = 8;
constexpr uint32_t kStatsSafe = At(0x0D19410);
constexpr uint32_t kScriptThreadCount = At(0x0D1FEC8);
constexpr uint32_t kStatGetBool = At(0x0D19860), kStatSetBool = At(0x0D194F8);
constexpr uint32_t kOffersToSkipIntro = gtav::script::Joaat("MPPLY_NO_MORE_TUTORIALS");
constexpr uint32_t kGetProfileSetting = At(0x0C885D0);
constexpr uint32_t kSetIntroDone = At(0x0CEFFB8);
constexpr uint32_t kIntroSetting = 914, kIntroDone = 2;
constexpr uint32_t kIntroStats[] = {gtav::script::Joaat("MP0_FM_INTRO_MISS_DONE"),
                                    gtav::script::Joaat("MP1_FM_INTRO_MISS_DONE")};

constexpr uint32_t kFrameCount = At(0x1DDDBEC);
constexpr uint32_t kSigninChanged = 0x0000000A;

struct State {
  bool on = false, seen = false, shown = false;
  uint32_t frame = 0;
  uint32_t out = 0;
  std::string logged;
  std::string warning;
  gtav::online::Facts facts;
  Clock::time_point next_check{};
  PPCFunc* player_ped_id = nullptr;
  PPCFunc* can_access = nullptr;
  PPCFunc* can_enter = nullptr;
  PPCFunc* players = nullptr;
  PPCFunc* stat_set_bool = nullptr;
  PPCFunc* stat_get_bool = nullptr;
  PPCFunc* get_profile_setting = nullptr;
  PPCFunc* set_intro_done = nullptr;
  PPCFunc* cloud_available = nullptr;
  PPCFunc* policies = nullptr;
  PPCFunc* cloud_data = nullptr;
  PPCFunc* cloud_requests = nullptr;
  PPCFunc* warning_message = nullptr;
  PPCFunc* in_progress = nullptr;
  PPCFunc* session_active = nullptr;
  PPCFunc* session_started = nullptr;
  PPCFunc* save_pending = nullptr;
  PPCFunc* profile_stat_group_read = nullptr;
  PPCFunc* stats_safe = nullptr;
  PPCFunc* use_offline_content = nullptr;
  PPCFunc* script_thread_count = nullptr;
};

State g;

void PutByte(uint8_t* base, uint32_t at, uint8_t value) {
  uint8_t* p = Host(base, at);
  if (*p == value) return;
  *p = value;
  Mark(base, at, 1);
}

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

void PutWord(uint8_t* base, uint32_t at, uint32_t value) {
  Put(Host(base, at), value);
  Mark(base, at, 4);
}

void Answer(PPCContext& ctx, uint8_t* base, uint32_t value) {
  const uint32_t result = Word(base, ctx.r3.u32);
  PutWord(base, result, value);
}

void PutGlobal(uint8_t* base, uint32_t index, uint32_t value) {
  if (!gtav::cheats::GlobalAddress(index & kGlobalBlock)) return;
  const uint32_t at = gtav::cheats::GlobalAddress(index);
  if (Word(base, at) != value) PutWord(base, at, value);
}

void SeeNetwork(bool seen) {
  g.seen = seen;
  rex::system::xam::SetNetworkSeen(seen);
  REXCVAR_SET(net_offline_sockets, seen);
  rex::system::kernel_state()->BroadcastNotification(kSigninChanged, 1);
  REXLOG_INFO("[online] the game {} the network", seen ? "sees" : "no longer sees");
}

void Switch(PPCContext& ctx, uint8_t* base, bool on) {
  if (on) gtav::online::BringBack(ctx, base);
  g.on = on;
  gtav::online::g_now = on;
  g.logged.clear();
  g.warning.clear();
  rex::system::xam::SetOnlinePlay(on);
  PutGlobal(base, kSkipSaveMigration, on);
  PutGlobal(base, kContentFromDisk, on);
  REXLOG_INFO("[online] {}", on ? "on" : "off");
  if (on) return gtav::online::StartJournal();
  gtav::online::ReleaseClock(base);
  gtav::online::EndJournal();
}

void ReadProfileStats(PPCContext& ctx, uint8_t* base) {
  if (Word(base, kProfileStats + kProfileStatsRead)) return;
  gtav::online::LoadServerStats(ctx, base);
  const PPCContext saved = ctx;
  for (uint32_t group = 0; group < kProfileStatGroups; ++group) {
    ctx.r1.u32 = (saved.r1.u32 - 512) & ~15u;
    ctx.r3.u64 = group;
    ctx.r4.u64 = 1;
    ctx.r5.u64 = 1;
    rex::ppc::CallGuest(g.profile_stat_group_read, ctx, base);
  }
  ctx = saved;
  PutWord(base, kProfileStats + kProfileStatsRead, 1);
  REXLOG_INFO("[online] profile stats: read, all of them marked as the server's");
}

void HoldNetwork(uint8_t* base) {
  const uint32_t gamer = Word(base, kGamerIndex);
  if (gamer >= 4 || !*Host(base, kSignedOnline)) return;
  PutByte(base, kTicketValid + gamer, 1);
  if (const uint32_t tunables = Word(base, kTunables)) {
    PutByte(base, tunables + kTunablesFinished, 1);
    PutByte(base, tunables + kTunablesLoaded, 1);
  }
  if (const uint32_t scripts = Word(base, kCloudScripts)) PutByte(base, scripts + kCloudScriptsLoaded, 1);
  if (!*Host(base, kStore + kStoreFetching)) PutByte(base, kStore + kStoreFinished, 1);
}

void HoldFlags(PPCContext& ctx, uint8_t* base) {
  if (Word(base, kGamerIndex) >= 4 || !*Host(base, kSignedOnline)) return;
  ReadProfileStats(ctx, base);
  PutGlobal(base, kSkipSaveMigration, 1);
  PutGlobal(base, kContentFromDisk, 1);
  for (uint32_t limit = 0; limit < kIdleLimitCount; ++limit) PutGlobal(base, kIdleLimits + limit, kIdleForever);
}

uint32_t Out() {
  if (!g.out) g.out = rex::system::kernel_memory()->SystemHeapAlloc(16);
  return g.out;
}

void LogState(PPCContext& ctx, uint8_t* base) {
  Put(Host(base, Out()), ~0u);
  const uint32_t access = gtav::script::Call(ctx, base, g.can_access, {g.out}) & 0xFF;
  const uint32_t enter = gtav::script::Call(ctx, base, g.can_enter, {0}) & 0xFF;
  const uint32_t cloud = gtav::script::Call(ctx, base, g.cloud_available, {0}) & 0xFF;
  const uint32_t active = gtav::script::Call(ctx, base, g.session_active, {0}) & 0xFF;
  const uint32_t started = gtav::script::Call(ctx, base, g.session_started, {0}) & 0xFF;
  const uint32_t playing = gtav::script::Call(ctx, base, g.in_progress, {0}) & 0xFF;
  const uint32_t safe = gtav::script::Call(ctx, base, g.stats_safe, {0}) & 0xFF;
  const uint32_t freemode =
      gtav::script::Call(ctx, base, g.script_thread_count, {gtav::script::Joaat("freemode")});
  const uint32_t story = gtav::script::Call(ctx, base, g.script_thread_count, {gtav::script::Joaat("main")});
  const uint32_t saving = gtav::script::Call(ctx, base, g.save_pending, {0}) & 0xFF;
  g.facts = {true, enter != 0, active != 0, freemode != 0, story != 0, saving != 0, false,
             int32_t(Word(base, gtav::cheats::GlobalAddress(kTransitionState))),
             gtav::script::Call(ctx, base, g.players, {0})};
  std::string line = fmt::format(
      "access {}, reason {}, enter {}, cloud {}, signed online {}, stats safe {}; session active {}, started {}, "
      "in progress {}, freemode {}; transition {}, reason {}",
      access, int32_t(Word(base, g.out)), enter, cloud, *Host(base, kSignedOnline), safe, active, started, playing,
      freemode,
      int32_t(Word(base, gtav::cheats::GlobalAddress(kTransitionState))),
      int32_t(Word(base, gtav::cheats::GlobalAddress(kTransitionReason))));
  if (line == g.logged) return;
  g.logged = std::move(line);
  REXLOG_INFO("[online] {}", g.logged);
}

bool StatBool(PPCContext& ctx, uint8_t* base, uint32_t stat) {
  Put(Host(base, g.out), 0);
  gtav::script::Call(ctx, base, g.stat_get_bool, {stat, g.out, ~0u});
  return Word(base, g.out) != 0;
}

void OfferToSkipIntro(PPCContext& ctx, uint8_t* base) {
  if (!Word(base, kProfileStats + kProfileStatsRead) || StatBool(ctx, base, kOffersToSkipIntro)) return;
  gtav::script::Call(ctx, base, g.stat_set_bool, {kOffersToSkipIntro, 1, 1});
  if (StatBool(ctx, base, kOffersToSkipIntro)) REXLOG_INFO("[online] a new character will be asked about the introduction");
}

void KeepIntroDone(PPCContext& ctx, uint8_t* base) {
  for (uint32_t character = 0; character < std::size(kIntroStats); ++character) {
    if (!StatBool(ctx, base, kIntroStats[character])) continue;
    g.facts.intro_done = true;
    const uint32_t marks = gtav::script::Call(ctx, base, g.get_profile_setting, {kIntroSetting + character});
    if (marks & kIntroDone) continue;
    gtav::script::Call(ctx, base, g.set_intro_done, {marks | kIntroDone, character});
    REXLOG_INFO("[online] character {} has finished the introduction: the game's mark of it is put back", character + 1);
  }
}

void Tick(PPCContext& ctx, uint8_t* base) {
  static bool inside = false;
  if (inside) return;
  if (!g.on) {
    const uint32_t frame = Word(base, kFrameCount);
    if (frame == g.frame) return;
    g.frame = frame;
  }
  const bool want = REXCVAR_GET(gtav_online), seen = want || g.shown || REXCVAR_GET(gtav_online_test_seen);
  if (seen && !g.seen) SeeNetwork(true);
  if (want != g.on) Switch(ctx, base, want);
  if (!seen && g.seen) SeeNetwork(false);
  inside = true;
  gtav::online::TickMenu(ctx, base, g.facts);
  if (g.seen) HoldNetwork(base);
  if (!g.on) {
    g.facts = {};
    inside = false;
    return;
  }
  HoldFlags(ctx, base);
  gtav::online::KeepSameGame(ctx, base);
  g.facts.story ? gtav::online::ReleaseClock(base) : gtav::online::HoldClock(base);
  gtav::online::LogSlots(base);
  gtav::online::TakePress(base);
  gtav::online::TakeCar(ctx, base);
  gtav::online::TakePartner(ctx, base);
  gtav::online::KeepJournal(Word(base, kFrameCount), g.facts.players);
  gtav::online::PollJoin();
  if (const auto now = Clock::now(); now >= g.next_check) {
    g.next_check = now + std::chrono::milliseconds(500);
    LogState(ctx, base);
    gtav::online::CompareGames(base);
    KeepIntroDone(ctx, base);
    OfferToSkipIntro(ctx, base);
    gtav::online::LeaveCode();
  }
  if (g.facts.freemode) gtav::online::KeepProgress(ctx, base);
  inside = false;
}

void PlayerPedId(PPCContext& ctx, uint8_t* base) {
  rex::ppc::CallGuest(g.player_ped_id, ctx, base);
  Tick(ctx, base);
}

void PoliciesUpToDate(PPCContext& ctx, uint8_t* base) {
  if (g.seen) return Answer(ctx, base, 1);
  rex::ppc::CallGuest(g.policies, ctx, base);
}

void CloudDataCorrect(PPCContext& ctx, uint8_t* base) {
  if (g.seen) return Answer(ctx, base, 1);
  rex::ppc::CallGuest(g.cloud_data, ctx, base);
}

void CloudRequestsFinished(PPCContext& ctx, uint8_t* base) {
  if (!g.seen) return rex::ppc::CallGuest(g.cloud_requests, ctx, base);
  const uint32_t timed_out = Word(base, Word(base, ctx.r3.u32 + 8));
  PutWord(base, timed_out, 0);
  Answer(ctx, base, 1);
}

void UseOfflineContent(PPCContext& ctx, uint8_t* base) {
  if (g.on) PutWord(base, Word(base, ctx.r3.u32 + 8), 1);
  rex::ppc::CallGuest(g.use_offline_content, ctx, base);
}

std::string Text(uint8_t* base, uint32_t at) {
  return at ? std::string(reinterpret_cast<const char*>(Host(base, at))) : std::string();
}

void WarningMessage(PPCContext& ctx, uint8_t* base) {
  const uint32_t args = Word(base, ctx.r3.u32 + 8);
  std::string shown = Text(base, Word(base, args)) + " " + Text(base, Word(base, args + 4)) + " " +
                      Text(base, Word(base, args + 12));
  if (g.on && shown != g.warning) {
    g.warning = std::move(shown);
    REXLOG_WARN("[online] the game says: {}", g.warning);
  }
  rex::ppc::CallGuest(g.warning_message, ctx, base);
}

PPCFunc* Replace(uint32_t address, PPCFunc* with) {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  PPCFunc* const was = dispatcher->GetFunction(address);
  if (with) dispatcher->SetFunction(address, with);
  return was;
}

}  // namespace

namespace gtav::online {

bool Active() { return g.on; }

void ShowNetwork(bool shown) { g.shown = shown; }

bool MayEnter(PPCContext& ctx, uint8_t* base) {
  return *Host(base, kSignedOnline) && (gtav::script::Call(ctx, base, g.can_access, {Out()}) & 0xFF);
}

void TickInPause(PPCContext& ctx, uint8_t* base) {
  g.frame = ~0u;
  gtav::script::Call(ctx, base, &PlayerPedId, {});
}

void Install() {
  g.can_access = Replace(kCanAccess, nullptr);
  g.can_enter = Replace(kCanEnter, nullptr);
  g.players = Replace(kPlayers, nullptr);
  g.stat_set_bool = Replace(kStatSetBool, nullptr);
  g.stat_get_bool = Replace(kStatGetBool, nullptr);
  g.get_profile_setting = Replace(kGetProfileSetting, nullptr);
  g.set_intro_done = Replace(kSetIntroDone, nullptr);
  g.cloud_available = Replace(kCloudAvailable, nullptr);
  g.in_progress = Replace(kInProgress, nullptr);
  g.session_active = Replace(kSessionActive, nullptr);
  g.session_started = Replace(kSessionStarted, nullptr);
  g.save_pending = Replace(kSavePending, nullptr);
  g.profile_stat_group_read = Replace(kProfileStatGroupRead, nullptr);
  g.stats_safe = Replace(kStatsSafe, nullptr);
  g.script_thread_count = Replace(kScriptThreadCount, nullptr);
  g.use_offline_content = Replace(kUseOfflineContent, &UseOfflineContent);
  g.warning_message = Replace(kWarning, &WarningMessage);
  g.player_ped_id = Replace(kPlayerPedId, &PlayerPedId);
  g.policies = Replace(kPoliciesUpToDate, &PoliciesUpToDate);
  g.cloud_data = Replace(kCloudDataCorrect, &CloudDataCorrect);
  g.cloud_requests = Replace(kCloudRequestsFinished, &CloudRequestsFinished);
  InstallSaves();
  InstallStats();
  InstallLog();
  InstallTest();
  InstallMenu();
  InstallContent();
  REXLOG_INFO("[online] built in, {}", REXCVAR_GET(gtav_online) ? "starts on" : "off until gtav_online is set");
}

}  // namespace gtav::online
