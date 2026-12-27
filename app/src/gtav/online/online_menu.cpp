#include "online_menu.h"

#include "../gtav_cheats.h"
#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "net/room_code.h"
#include "online_peer.h"
#include "online_saves.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

REXCVAR_DECLARE(bool, gtav_online);
REXCVAR_DECLARE(bool, gtav_online_internet);
REXCVAR_DECLARE(bool, gtav_peer_join);
REXCVAR_DECLARE(std::string, gtav_online_code);

namespace {

using namespace gtav::guest;
using gtav::online::Facts;
using gtav::script::Call;
using Clock = std::chrono::steady_clock;
using Setting = blur::GameMenuDialog::Setting;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kFeedBegin = At(0x0C80038), kFeedText = At(0x0C808F8), kFeedEnd = At(0x0C80458);
constexpr uint32_t kKeyboardShow = At(0x0C896C8), kKeyboardUpdate = At(0x0C89738), kKeyboardResult = At(0x0C89770);
constexpr uint32_t kStartOnline = 2;
constexpr uint32_t kKeyboardLetters = 0, kKeyboardDone = 1, kKeyboardOpen = 0;
constexpr uint32_t kCodeLength = gtav::online::room_code::kShownLength + 1;
constexpr int kRussian = 6, kChineseSimplified = 10, kChineseTraditional = 11;
constexpr auto kSayCodeEvery = std::chrono::seconds(20);
constexpr auto kStoryFor = std::chrono::seconds(5);
constexpr auto kStartWithin = std::chrono::seconds(30), kAnswerWithin = std::chrono::seconds(120);
constexpr auto kAloneFor = std::chrono::seconds(5);
constexpr int32_t kNotStarted = 0, kOver = 66;
constexpr std::string_view kPrefix = "online ";

struct Words {
  const char* en;
  const char* ru;
  const char* zh;
};

constexpr Words kRow = {"GTA Online", "Сетевая игра", "网络游戏"};
constexpr Words kAlone = {"Play alone", "Играть одному", "单人游玩"};
constexpr Words kCreate = {"Create a game", "Создать игру", "创建游戏"};
constexpr Words kJoin = {"Join by code", "Войти по коду", "输入代码加入"};
constexpr Words kHelp = {
    "GTA Online without the publisher's servers: your own character, saved on this console; leave it from the game's "
    "pause menu",
    "GTA Online без серверов издателя: свой персонаж, он хранится на этой консоли; выйти можно в меню паузы игры",
    "不使用发行商服务器的 GTA Online：角色保存在本机；可从游戏的暂停菜单退出"};
constexpr Words kStarting = {"GTA Online is starting", "Запускаю сетевую игру", "正在启动网络游戏"};
constexpr Words kCode = {"Game code: ", "Код игры: ", "游戏代码："};
constexpr Words kLooking = {"Looking for your friend", "Ищу друга", "正在寻找好友"};
constexpr Words kFound = {"Your friend is here: ", "Друг на связи: ", "好友已连接："};
constexpr Words kLost = {"Lost touch with your friend, waiting for them", "Связь с другом пропала, жду его",
                         "与好友失去联系，正在等待"};
constexpr Words kNewcomer = {"Create your character first, then you will join your friend",
                             "Сначала создай персонажа, потом попадёшь к другу", "请先创建角色，然后加入好友"};
constexpr Words kBadCode = {"Wrong code: a typo or different versions", "Код не подходит: опечатка или разные версии",
                            "代码无效：输入有误或游戏版本不同"};
constexpr Words kNobody = {"Your friend was not found. Is the game created?", "Друг не нашёлся. Игра создана?",
                           "找不到好友。对方创建游戏了吗？"};
constexpr Words kNotNow = {"Not now: finish the mission first", "Сейчас нельзя: сначала закончи миссию",
                           "现在不行：请先完成任务"};
constexpr Words kNoNetwork = {"No internet connection", "Нет связи с интернетом", "没有网络连接"};
constexpr Words kNoMeeting = {"The meeting place does not answer, try again later", "Место встречи не отвечает, попробуй позже",
                              "会合服务器没有响应，请稍后再试"};
constexpr Words kNoRoute = {"The routers do not let you through: turn on \"Open a router port\"",
                            "Роутеры не пускают напрямую: включи «Открыть порт роутера»",
                            "路由器不允许直接连接：请开启“打开路由器端口”"};
constexpr Words kNoRandom = {"This console gives no random numbers: the network stays closed",
                             "Консоль не даёт случайных чисел: сеть не открыта", "主机无法提供随机数：网络未开启"};
constexpr Words kVersions = {"Different versions: update both games", "Версии разные: обновите обе игры",
                             "版本不同：请双方更新游戏"};

constexpr Words kRouter = {"Open a router port", "Открыть порт роутера", "打开路由器端口"};
constexpr Words kRouterHelp = {
    "If the routers do not let you through to a friend: while the game with them goes on, your router keeps one port open "
    "(UPnP); it is closed when you leave",
    "Если роутеры не пускают к другу: пока идёт игра с ним, твой роутер держит открытым один порт (UPnP), при выходе порт "
    "закрывается",
    "如果路由器不允许与好友直接连接：联机期间路由器会打开一个端口（UPnP），退出后关闭"};
constexpr Words kOff = {"Off", "Выкл.", "关"};
constexpr Words kOn = {"On", "Вкл.", "开"};

enum class Wish { kNone, kAlone, kCreate, kJoin };
enum class Step { kIdle, kKeyboard, kWaiting, kEntering, kPlaying };

struct Menu {
  blur::GameMenuRowsHook rows = nullptr;
  blur::GameMenuCommandHook command = nullptr;
  std::atomic<int> language{0};
  std::atomic<Wish> asked{Wish::kNone};
  Wish wish = Wish::kNone;
  Step step = Step::kIdle;
  Clock::time_point since{}, story_since{}, code_said{}, together{};
  gtav::online::SessionInfo joined{};
  std::string friend_said;
  const Words* problem_said = nullptr;
  bool moved = false;
  PPCFunc* feed_begin = nullptr;
  PPCFunc* feed_text = nullptr;
  PPCFunc* feed_end = nullptr;
  PPCFunc* keyboard_show = nullptr;
  PPCFunc* keyboard_update = nullptr;
  PPCFunc* keyboard_result = nullptr;
};

Menu g;

const char* In(const Words& words) {
  switch (g.language) {
    case kRussian: return words.ru;
    case kChineseSimplified:
    case kChineseTraditional: return words.zh;
  }
  return words.en;
}

uint32_t Put(const PPCContext& ctx, uint8_t* base, uint32_t offset, std::string_view text) {
  const uint32_t at = ((ctx.r1.u32 - 512) & ~15u) + offset;
  std::memcpy(base + at, text.data(), text.size());
  base[at + text.size()] = 0;
  return at;
}

void Say(PPCContext& ctx, uint8_t* base, const std::string& text) {
  REXLOG_INFO("[online] to the player: {}", text.substr(0, text.find(": ")));
  Call(ctx, base, g.feed_begin, {Put(ctx, base, 400, "STRING")});
  Call(ctx, base, g.feed_text, {Put(ctx, base, 408, text)});
  Call(ctx, base, g.feed_end, {0, 1});
}

void Rows(std::vector<Setting>& rows, int language, const std::string& file) {
  g.rows(rows, language, file);
  g.language = language;
  Setting row;
  row.label = In(kRow);
  row.key = "gtav_online_menu";
  row.help = In(kHelp);
  row.action = true;
  row.always_in_file = false;
  row.choices.push_back({In(kAlone), "online alone", "", true});
  if (REXCVAR_GET(gtav_online_internet)) {
    row.choices.push_back({In(kCreate), "online create", "", true});
    row.choices.push_back({In(kJoin), "online join", "", true});
  }
  if (REXCVAR_GET(gtav_online_internet)) {
    Setting router;
    router.label = In(kRouter);
    router.key = "gtav_online_upnp";
    router.help = In(kRouterHelp);
    router.always_in_file = false;
    router.choices = {{In(kOff), "false", "false"}, {In(kOn), "true", "true"}};
    rows.insert(rows.begin(), std::move(router));
  }
  rows.insert(rows.begin(), std::move(row));
}

void Command(const std::string& command) {
  if (!command.starts_with(kPrefix)) return g.command(command);
  const std::string_view what = std::string_view(command).substr(kPrefix.size());
  g.asked = what == "create" ? Wish::kCreate : what == "join" ? Wish::kJoin : Wish::kAlone;
}

void Begin(PPCContext& ctx, uint8_t* base, const std::string& code) {
  REXCVAR_SET(gtav_online_code, code);
  REXCVAR_SET(gtav_online, true);
  g.step = Step::kWaiting;
  g.since = Clock::now();
  g.friend_said.clear();
  g.problem_said = nullptr;
  Say(ctx, base, In(g.wish == Wish::kJoin ? kLooking : kStarting));
}

void End(PPCContext& ctx, uint8_t* base, const Words* why) {
  if (why) Say(ctx, base, In(*why));
  REXCVAR_SET(gtav_online, false);
  REXCVAR_SET(gtav_online_code, std::string());
  g.step = Step::kIdle;
}

void OpenKeyboard(PPCContext& ctx, uint8_t* base) {
  const uint32_t empty = Put(ctx, base, 400, "");
  Call(ctx, base, g.keyboard_show,
       {kKeyboardLetters, empty, empty, empty, empty, empty, empty, kCodeLength});
  g.step = Step::kKeyboard;
}

void ReadKeyboard(PPCContext& ctx, uint8_t* base) {
  const uint32_t state = Call(ctx, base, g.keyboard_update, {0});
  if (state == kKeyboardOpen) return;
  g.step = Step::kIdle;
  if (state != kKeyboardDone) return;
  const std::string code = reinterpret_cast<const char*>(base + Call(ctx, base, g.keyboard_result, {0}));
  if (!gtav::online::room_code::Read(code)) return End(ctx, base, &kBadCode);
  Begin(ctx, base, code);
}

bool InTouch(const gtav::online::Player& peer) {
  return gtav::online::PeerReach(peer.ip) == gtav::online::Reach::kHeard;
}

void SayFriend(PPCContext& ctx, uint8_t* base) {
  const auto peer = gtav::online::Peer();
  if (!peer) return;
  if (!InTouch(*peer)) {
    if (!g.friend_said.empty()) Say(ctx, base, In(kLost));
    g.friend_said.clear();
    return;
  }
  if (peer->name == g.friend_said) return;
  g.friend_said = peer->name;
  Say(ctx, base, In(kFound) + peer->name);
}

const Words* Problem() {
  using gtav::online::Trouble;
  if (gtav::online::PeerIsAnotherVersion()) return &kVersions;
  switch (gtav::online::WhyNoFriend()) {
    case Trouble::kNone: return nullptr;
    case Trouble::kNoNetwork: return &kNoNetwork;
    case Trouble::kNoMeeting: return &kNoMeeting;
    case Trouble::kNobody: return &kNobody;
    case Trouble::kNoRoute: return &kNoRoute;
    case Trouble::kNoRandom: return &kNoRandom;
  }
  return nullptr;
}

void SayCode(PPCContext& ctx, uint8_t* base) {
  if (const Words* problem = Problem(); problem != g.problem_said) {
    g.problem_said = problem;
    if (problem) Say(ctx, base, In(*problem));
  }
  const std::string code = gtav::online::RoomCode();
  const auto now = Clock::now();
  if (code.empty() || now - g.code_said < kSayCodeEvery) return;
  g.code_said = now;
  Say(ctx, base, In(kCode) + code);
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
  const auto peer = gtav::online::Peer();
  if (facts.freemode && facts.players > 1) g.joined = {};
  if (!facts.freemode || !facts.intro_done || facts.transition != kOver || facts.players != 1 || !peer || !peer->hosts ||
      !InTouch(*peer) || peer->session == g.joined)
    g.together = Clock::now();
  else if (Clock::now() - g.together > kAloneFor)
    Join(*peer);
}

void Enter(PPCContext& ctx, uint8_t* base) {
  g.joined = {};
  const bool newcomer = g.wish == Wish::kJoin && !gtav::online::HasCharacter();
  if (newcomer) Say(ctx, base, In(kNewcomer));
  if (g.wish == Wish::kJoin && !newcomer)
    Join(*gtav::online::Peer());
  else
    StartOnline(base, true);
  g.step = Step::kEntering;
  g.since = g.story_since = Clock::now();
  g.moved = false;
}

void WatchEntering(PPCContext& ctx, uint8_t* base, const Facts& facts) {
  g.moved |= facts.transition != kNotStarted && facts.transition != kOver;
  if (facts.freemode) {
    g.step = Step::kPlaying;
  } else if (!g.moved && Clock::now() - g.since > (g.wish == Wish::kJoin ? kAnswerWithin : kStartWithin)) {
    StartOnline(base, false);
    End(ctx, base, &kNotNow);
  }
}

bool BackInStory(const Facts& facts) {
  if (!facts.story || facts.freemode || facts.session || (g.step == Step::kEntering && !g.moved)) {
    g.story_since = Clock::now();
    return false;
  }
  return Clock::now() - g.story_since > kStoryFor;
}

PPCFunc* Native(uint32_t address) {
  return rex::system::kernel_state()->function_dispatcher()->GetFunction(address);
}

}  // namespace

namespace gtav::online {

blur::GameMenuRowsHook MenuRows(blur::GameMenuRowsHook rows) {
  g.rows = rows;
  return &Rows;
}

blur::GameMenuCommandHook MenuCommand(blur::GameMenuCommandHook command) {
  g.command = command;
  return &Command;
}

void InstallMenu() {
  g.feed_begin = Native(kFeedBegin);
  g.feed_text = Native(kFeedText);
  g.feed_end = Native(kFeedEnd);
  g.keyboard_show = Native(kKeyboardShow);
  g.keyboard_update = Native(kKeyboardUpdate);
  g.keyboard_result = Native(kKeyboardResult);
}

void TickMenu(PPCContext& ctx, uint8_t* base, const Facts& facts) {
  if (const Wish asked = g.asked.exchange(Wish::kNone); asked != Wish::kNone && g.step == Step::kIdle && !facts.on) {
    g.wish = asked;
    if (asked == Wish::kJoin) return OpenKeyboard(ctx, base);
    return Begin(ctx, base, asked == Wish::kCreate ? "host" : "");
  }
  switch (g.step) {
    case Step::kIdle: return;
    case Step::kKeyboard: return ReadKeyboard(ctx, base);
    case Step::kWaiting: {
      if (g.wish == Wish::kJoin)
        if (const Words* why = Problem()) return End(ctx, base, why);
      SayFriend(ctx, base);
      const auto peer = Peer();
      if (facts.can_enter && (g.wish != Wish::kJoin || (peer && peer->hosts))) Enter(ctx, base);
      return;
    }
    case Step::kEntering:
    case Step::kPlaying:
      if (g.step == Step::kEntering) WatchEntering(ctx, base, facts);
      if (g.wish == Wish::kCreate) SayCode(ctx, base);
      if (g.wish != Wish::kAlone) SayFriend(ctx, base);
      if (g.wish == Wish::kJoin && g.step == Step::kPlaying) FollowHost(facts);
      if (g.step != Step::kIdle && BackInStory(facts)) End(ctx, base, nullptr);
      return;
  }
}

}  // namespace gtav::online
