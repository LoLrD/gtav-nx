#include "online_menu.h"

#include "../gtav_cheats.h"
#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "../gtav_words.h"
#include "../menu/game_menu.h"
#include "net/room_code.h"
#include "online_peer.h"
#include "online_saves.h"
#include "online_tab.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <set>
#include <string>
#include <string_view>
#include <utility>

REXCVAR_DECLARE(bool, gtav_online);
REXCVAR_DECLARE(bool, gtav_peer_join);
REXCVAR_DECLARE(std::string, gtav_online_code);

namespace {

using namespace gtav::guest;
using gtav::online::Facts;
using gtav::Words;
using gtav::script::Call;
using Clock = std::chrono::steady_clock;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFeedBegin = At(0x0C80038), kFeedText = At(0x0C808F8), kFeedEnd = At(0x0C80458);
constexpr size_t kFeedPart = 99;
constexpr uint32_t kPauseMenu = At(0x0C835D8);
constexpr uint32_t kKeyboardShow = At(0x0C896C8), kKeyboardUpdate = At(0x0C89738), kKeyboardResult = At(0x0C89770);
constexpr uint32_t kStartOnline = 2;
constexpr uint32_t kInvites = At(0x1CACFE0), kInviteAgreed = 3, kInviteTaken = 15, kInviteSession = 24;
constexpr uint32_t kKeyboardLetters = 0, kKeyboardDone = 1, kKeyboardOpen = 0;
constexpr uint32_t kCodeLength = gtav::online::room_code::kShownLength + 1;
constexpr auto kSayCodeEvery = std::chrono::minutes(3);
constexpr auto kStoryFor = std::chrono::seconds(5), kSavedWithin = std::chrono::seconds(30);
constexpr auto kStartWithin = std::chrono::seconds(30), kAnswerWithin = std::chrono::seconds(120);
constexpr auto kAloneFor = std::chrono::seconds(5), kSettlesFor = std::chrono::seconds(5);
constexpr int32_t kNotStarted = 0, kOver = 66;
constexpr const char* kJoinTitle = "PM_FRESES";
constexpr const char* kInviteTitle = "PM_CRESES";

constexpr Words kCode = {"Game code: ", "Код игры: ", "遊戲代碼："};
constexpr Words kTellCode = {
    "~n~Give it to your friend. They need to choose Online, then Join by Code.~n~While your game is open to a friend, "
    "they and the public servers see the address of your console.",
    "~n~Назовите его другу. Ему нужно выбрать «Сеть», «Войти по коду».~n~Пока игра открыта для друга, он и общие "
    "серверы видят адрес вашей консоли.",
    "~n~請將代碼告訴好友。對方需選擇「線上」，再選擇「輸入代碼加入」。~n~遊戲對好友開放期間，對方與公用伺服器會看到您主機的位址。"};
constexpr Words kLooking = {"Looking for your friend", "Ищу друга", "正在尋找好友"};
constexpr Words kFound = {"Your friend is here: ", "Друг на связи: ", "好友已連線："};
constexpr Words kLost = {"Lost touch, waiting: ", "Связь пропала, жду: ", "失去連線，正在等待："};
constexpr Words kLostWithHost = {"The host has left, and only the host could connect you with ",
                                 "Хозяин ушёл, а вы слышали друг друга только через него: ",
                                 "主機已離開，你們只能透過主機連線："};
constexpr Words kNewcomer = {"Create your character first, then you will join your friend",
                             "Сначала создайте персонажа, потом вы попадёте к другу", "請先建立角色，然後加入好友"};
constexpr Words kBadCode = {"This code does not fit. Check it and enter it again",
                            "Код не подходит. Проверьте его и введите ещё раз", "代碼不正確。請檢查後重新輸入"};
constexpr Words kNobody = {"Your friend was not found. Did they choose Invite a Friend?",
                           "Друг не нашёлся. Он выбрал «Позвать друга»?", "找不到好友。對方選擇「邀請好友」了嗎？"};
constexpr Words kNotNow = {"Not now: finish the mission first", "Сейчас нельзя: сначала закончите миссию",
                           "現在無法使用：請先完成任務"};
constexpr Words kNoAnswer = {"You did not answer, joining is cancelled", "Вы не ответили, вход отменён", "您沒有回應，已取消加入"};
constexpr Words kNoNetwork = {"No internet connection", "Нет связи с интернетом", "沒有網路連線"};
constexpr Words kNoMeeting = {"The meeting place does not answer, try again later",
                              "Место встречи не отвечает, попробуйте позже", "會合伺服器沒有回應，請稍後再試"};
constexpr Words kNoRoute = {"The routers do not let you through to each other: try another network",
                            "Роутеры не пускают вас друг к другу: попробуйте другую сеть",
                            "路由器不允許你們直接連線：請換一個網路"};
constexpr Words kMyNetwork = {"Your network does not let your friend in: try another one",
                              "Ваша сеть не пускает друга: попробуйте подключиться к другой", "您的網路不允許好友連線：請換一個網路"};
constexpr Words kFriendNetwork = {"Your friend's network does not let you in: ask them to try another one",
                                  "Сеть друга не пускает вас: попросите его подключиться к другой",
                                  "好友的網路不允許您連線：請對方換一個網路"};
constexpr Words kNoRandom = {"This console gives no random numbers: the network stays closed",
                             "Консоль не даёт случайных чисел: сеть не открыта", "主機無法提供隨機數：網路未開啟"};
constexpr Words kBroughtBack = {"Your character was brought back from the copy of ", "Ваш персонаж восстановлен из копии от ",
                                "您的角色已從備份還原，備份日期："};
constexpr Words kVersions = {"Different versions: update both games", "Версии разные: обновите обе игры",
                             "版本不同：請雙方更新遊戲"};
constexpr Words kFiles = {"You and your friend have different game files", "У вас с другом разные файлы игры",
                          "您與好友的遊戲檔案不同"};

enum class Wish { kNone, kAlone, kCreate, kJoin };
enum class Step { kIdle, kKeyboard, kWaiting, kEntering, kPlaying };

struct Menu {
  std::atomic<int> language{0};
  std::atomic<bool> code_asked{false};
  Wish wish = Wish::kNone;
  Step step = Step::kIdle;
  Clock::time_point since{}, left_at{}, story_since{}, code_said{}, together{}, arrived{};
  gtav::online::SessionInfo joined{};
  std::set<std::string> friends_said;
  const Words* problem_said = nullptr;
  int32_t transition_before = 0;
  bool moved = false, inside = false, asked = false, agreed = false;
  std::string code;
  PPCFunc* feed_begin = nullptr;
  PPCFunc* feed_text = nullptr;
  PPCFunc* feed_end = nullptr;
  PPCFunc* pause_menu = nullptr;
  PPCFunc* keyboard_show = nullptr;
  PPCFunc* keyboard_update = nullptr;
  PPCFunc* keyboard_result = nullptr;
};

Menu g;

const char* Shown(const Words& words) { return gtav::In(g.language, words); }

uint32_t Put(const PPCContext& ctx, uint8_t* base, uint32_t offset, std::string_view text) {
  const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + offset;
  std::memcpy(base + at, text.data(), text.size());
  base[at + text.size()] = 0;
  return at;
}

void Say(PPCContext& ctx, uint8_t* base, const std::string& text) {
  REXLOG_INFO("[online] to the player: {}", text.substr(0, text.find(": ")));
  Call(ctx, base, g.feed_begin, {Put(ctx, base, 384, text.size() > kFeedPart ? "GTAVNX_FEED" : "STRING")});
  for (size_t at = 0; at < text.size();) {
    size_t size = std::min(kFeedPart, text.size() - at);
    while (at + size < text.size() && (uint8_t(text[at + size]) & 0xC0) == 0x80) --size;
    Call(ctx, base, g.feed_text, {Put(ctx, base, 408, std::string_view(text).substr(at, size))});
    at += size;
  }
  Call(ctx, base, g.feed_end, {0, 1});
}

void Begin(PPCContext& ctx, uint8_t* base, const std::string& code) {
  REXCVAR_SET(gtav_online_code, code);
  REXCVAR_SET(gtav_online, true);
  g.inside = false;
  g.step = Step::kWaiting;
  g.since = Clock::now();
  g.friends_said.clear();
  g.problem_said = nullptr;
  Say(ctx, base, Shown(kLooking));
}

void End(PPCContext& ctx, uint8_t* base, const Words* why) {
  if (why) Say(ctx, base, Shown(*why));
  REXCVAR_SET(gtav_online, false);
  REXCVAR_SET(gtav_online_code, std::string());
  g.step = Step::kIdle;
}

void GiveUp(PPCContext& ctx, uint8_t* base, const Words* why) {
  if (!g.inside) return End(ctx, base, why);
  Say(ctx, base, Shown(*why));
  gtav::online::CloseRoom();
  g.wish = Wish::kAlone;
  g.step = Step::kPlaying;
}

void LookForFriend(PPCContext& ctx, uint8_t* base, const std::string& code, bool inside) {
  g.wish = Wish::kJoin;
  if (!inside) return Begin(ctx, base, code);
  g.inside = true;
  g.friends_said.clear();
  if (!gtav::online::JoinFriend(code)) return GiveUp(ctx, base, &kNoNetwork);
  g.step = Step::kWaiting;
  Say(ctx, base, Shown(kLooking));
}

void OpenKeyboard(PPCContext& ctx, uint8_t* base) {
  const uint32_t empty = Put(ctx, base, 400, ""), title = Put(ctx, base, 408, kJoinTitle);
  Call(ctx, base, g.keyboard_show,
       {kKeyboardLetters, title, empty, empty, empty, empty, empty, kCodeLength});
  g.step = Step::kKeyboard;
}

void ReadKeyboard(PPCContext& ctx, uint8_t* base, bool inside) {
  const uint32_t state = Call(ctx, base, g.keyboard_update, {0});
  if (state == kKeyboardOpen) return;
  g.step = inside ? Step::kPlaying : Step::kIdle;
  if (state != kKeyboardDone) return;
  const std::string code = reinterpret_cast<const char*>(base + Call(ctx, base, g.keyboard_result, {0}));
  const bool paused = gtav::menu::PauseMenuOpen(base);
  if (!gtav::online::room_code::Read(code))
    return paused ? gtav::online::ShowWindow(kJoinTitle, Shown(kBadCode)) : Say(ctx, base, Shown(kBadCode));
  if (paused) Call(ctx, base, g.pause_menu, {0});
  LookForFriend(ctx, base, code, inside);
}

bool InTouch(const gtav::online::Player& peer) {
  return gtav::online::PeerReach(peer.ip) == gtav::online::Reach::kHeard;
}

void SayFriends(PPCContext& ctx, uint8_t* base) {
  for (const auto& player : gtav::online::Players()) {
    if (InTouch(player) == g.friends_said.contains(player.name)) continue;
    const Words& lost = !player.direct && gtav::online::HostIsQuiet() ? kLostWithHost : kLost;
    Say(ctx, base, Shown(InTouch(player) ? kFound : lost) + player.name);
    if (!g.friends_said.erase(player.name)) g.friends_said.insert(player.name);
  }
}

const Words* Problem() {
  using gtav::online::Trouble;
  if (gtav::online::PeerIsAnotherVersion()) return &kVersions;
  if (gtav::online::FriendHasOtherFiles()) return &kFiles;
  switch (gtav::online::WhyNoFriend()) {
    case Trouble::kNone: return nullptr;
    case Trouble::kNoNetwork: return &kNoNetwork;
    case Trouble::kNoMeeting: return &kNoMeeting;
    case Trouble::kNobody: return &kNobody;
    case Trouble::kNoRoute: return &kNoRoute;
    case Trouble::kMyNetwork: return &kMyNetwork;
    case Trouble::kFriendNetwork: return &kFriendNetwork;
    case Trouble::kNoRandom: return &kNoRandom;
  }
  return nullptr;
}

void SayCode(PPCContext& ctx, uint8_t* base) {
  if (const Words* problem = Problem(); problem != g.problem_said) {
    g.problem_said = problem;
    if (problem) Say(ctx, base, Shown(*problem));
  }
  const std::string code = gtav::online::RoomCode();
  const auto now = Clock::now();
  if (code.empty() || now - g.code_said < kSayCodeEvery) return;
  g.code_said = now;
  Say(ctx, base, Shown(kCode) + code);
}

void StartOnline(uint8_t* base, bool on) {
  const uint32_t start = gtav::cheats::GlobalAddress(kStartOnline);
  gtav::guest::Put(Host(base, start), on);
  Mark(base, start, 4);
}

void Join(const gtav::online::Player& peer) {
  g.joined = peer.session;
  g.together = Clock::now();
  REXCVAR_SET(gtav_peer_join, true);
}

void FollowHost(const Facts& facts) {
  const auto peer = gtav::online::RoomHost();
  if (facts.freemode && facts.players > 1) g.joined = {};
  if (!facts.freemode || !facts.intro_done || facts.transition != kOver || facts.players != 1 || !peer || !peer->hosts ||
      !InTouch(*peer) || peer->session == g.joined)
    g.together = Clock::now();
  else if (Clock::now() - g.together > kAloneFor)
    Join(*peer);
}

void Enter(PPCContext& ctx, uint8_t* base, const Facts& facts, const gtav::online::Player& host) {
  g.joined = {};
  if (gtav::online::HasCharacter()) {
    Join(host);
  } else {
    Say(ctx, base, Shown(kNewcomer));
    StartOnline(base, true);
  }
  g.step = Step::kEntering;
  g.since = g.story_since = Clock::now();
  g.transition_before = facts.transition;
  g.moved = g.asked = g.agreed = false;
}

bool Refused(uint8_t* base) {
  const uint8_t* const invites = Host(base, kInvites);
  const bool held = Get(invites + kInviteSession) || Get(invites + kInviteSession + 4);
  g.asked |= held;
  g.agreed |= invites[kInviteAgreed] || invites[kInviteTaken];
  return g.asked && !held && !g.agreed;
}

void WatchEntering(PPCContext& ctx, uint8_t* base, const Facts& facts) {
  g.moved |= facts.transition != g.transition_before && facts.transition != kNotStarted && facts.transition != kOver;
  if (facts.freemode) {
    g.step = Step::kPlaying;
  } else if (!g.moved && Refused(base)) {
    REXLOG_INFO("[online] the player does not want to join");
    End(ctx, base, nullptr);
  } else if (!g.moved && Clock::now() - g.since > (g.wish == Wish::kJoin ? kAnswerWithin : kStartWithin)) {
    StartOnline(base, false);
    End(ctx, base, g.asked ? &kNoAnswer : &kNotNow);
  }
}

bool BackInStory(const Facts& facts) {
  if (!facts.story || facts.freemode || facts.session || (g.step == Step::kEntering && !g.moved)) {
    g.left_at = g.story_since = Clock::now();
    return false;
  }
  if ((facts.saving || facts.transition != kOver) && Clock::now() - g.left_at < kSavedWithin) g.story_since = Clock::now();
  return Clock::now() - g.story_since > kStoryFor;
}

PPCFunc* Native(uint32_t address) {
  return rex::system::kernel_state()->function_dispatcher()->GetFunction(address);
}

}  // namespace

namespace gtav::online {

void InstallMenu() {
  g.feed_begin = Native(kFeedBegin);
  g.feed_text = Native(kFeedText);
  g.feed_end = Native(kFeedEnd);
  g.pause_menu = Native(kPauseMenu);
  g.keyboard_show = Native(kKeyboardShow);
  g.keyboard_update = Native(kKeyboardUpdate);
  g.keyboard_result = Native(kKeyboardResult);
  InstallTab();
}

void AskForCode() { g.code_asked = true; }

void ShowInvitation() {
  const std::string code = Invite();
  if (!code.empty()) return ShowWindow(kInviteTitle, Shown(kCode) + code + Shown(kTellCode));
  const Words* problem = Problem();
  ShowWindow(kInviteTitle, Shown(problem ? *problem : kNoNetwork));
}

void FollowGame() {
  if (g.step != Step::kIdle) return;
  REXCVAR_SET(gtav_online, true);
  g.wish = Wish::kAlone;
  g.step = Step::kEntering;
  g.inside = false;
  g.moved = g.asked = g.agreed = false;
  g.transition_before = kNotStarted;
  g.since = g.story_since = Clock::now();
}

std::string Invite() {
  const std::string code = InviteFriend();
  if (code.empty()) return code;
  if (g.wish != Wish::kJoin) g.wish = Wish::kCreate;
  g.code_said = Clock::now();
  g.problem_said = nullptr;
  g.step = Step::kPlaying;
  return code;
}

bool JoinByCode(const std::string& code) {
  if (!room_code::Read(code)) return false;
  g.code = code;
  return true;
}

void TickMenu(PPCContext& ctx, uint8_t* base, const Facts& facts) {
  g.language = menu::LanguageRow(base);
  TickTab(ctx, base);
  if (!facts.freemode || facts.transition != kOver)
    g.arrived = Clock::now();
  else if (Clock::now() - g.arrived > kSettlesFor)
    if (const auto date = BroughtBack()) Say(ctx, base, Shown(kBroughtBack) + *date);
  if (const std::string code = std::exchange(g.code, {}); !code.empty()) return LookForFriend(ctx, base, code, facts.on);
  if (g.code_asked.exchange(false) && (facts.freemode || (g.step == Step::kIdle && !facts.on)))
    return OpenKeyboard(ctx, base);
  switch (g.step) {
    case Step::kIdle:
      if (facts.freemode) g.step = Step::kPlaying;
      return;
    case Step::kKeyboard: return ReadKeyboard(ctx, base, facts.on);
    case Step::kWaiting: {
      if (g.inside && BackInStory(facts)) return End(ctx, base, nullptr);
      if (const Words* why = Problem()) return GiveUp(ctx, base, why);
      SayFriends(ctx, base);
      const auto peer = RoomHost();
      if ((facts.can_enter || g.inside) && peer && peer->hosts) Enter(ctx, base, facts, *peer);
      return;
    }
    case Step::kEntering:
    case Step::kPlaying:
      if (g.step == Step::kEntering) WatchEntering(ctx, base, facts);
      if (g.wish != Wish::kAlone) {
        if (g.wish == Wish::kCreate || KeepsRoom()) SayCode(ctx, base);
        SayFriends(ctx, base);
        if (g.step == Step::kPlaying && !KeepsRoom())
          FollowHost(facts);
        else
          g.together = Clock::now();
      }
      if (g.step != Step::kIdle && BackInStory(facts)) End(ctx, base, nullptr);
      return;
  }
}

}  // namespace gtav::online
