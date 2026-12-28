#include "gtav_cheat_menu.h"

#include "game_menu.h"
#include "gtav_cheat_lists.h"
#include "gtav_cheat_menu_text.h"
#include "gtav_cheats.h"
#include "gtav_menu_keys.h"
#include "gtav_words.h"
#include "menu/switch_buttons.h"
#include "mods/gtav_mods_menu.h"
#include "mods/gtav_mods_text.h"
#include "online/online.h"

#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/ui/imgui_drawer.h>
#if REX_PLATFORM_SWITCH
#include <rex/ui/switch_imgui_input.h>
#endif
#include <rex/ui/keybinds.h>
#include <rex/ui/ui_event.h>
#include <rex/ui/virtual_key.h>
#include <rex/ui/windowed_app_context.h>

#include <algorithm>
#include <chrono>
#include <deque>
#include <initializer_list>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_debug_menu, false, "GTAV",
                    "Test builds: the test places and the place to the log on the game menu's Cheats tab");

namespace {

using gtav::In;
using gtav::Words;
using gtav::cheats::CheatText;
using gtav::cheats::Group;
using gtav::cheats::Item;
using gtav::cheats::Refusal;
using gtav::cheats::State;
using gtav::cheats::TextOf;
using gtav::menu::kKeyGap;
using gtav::menu::MenuButton;
using gtav::menu::MenuKey;
using gtav::mods::ModText;
using Clock = std::chrono::steady_clock;
using Setting = blur::GameMenuDialog::Setting;

constexpr std::string_view kListCommand = "list ";

enum class Page { kMain, kVehicles, kPlaces, kPeople, kRest };

struct List {
  Page page;
  const char *name, *key;
  std::span<const Group> groups;
  CheatText help, take, chosen;
};

constexpr List kLists[] = {
    {Page::kVehicles, "vehicles", "gtav_cheat_vehicles", gtav::cheats::kVehicleGroups, CheatText::kVehiclesHelp,
     CheatText::kKeyTake, CheatText::kLastCar},
    {Page::kPlaces, "places", "gtav_cheat_teleport", gtav::cheats::kPlaceGroups, CheatText::kPlacesHelp,
     CheatText::kKeyGo, CheatText::kLastPlace},
    {Page::kPeople, "people", "gtav_cheat_character", gtav::cheats::kPeopleGroups, CheatText::kPeopleHelp,
     CheatText::kKeyBecome, CheatText::kYouNow},
};

struct CodeRow {
  Words label;
  const char* name;
  CheatText help;
};

constexpr CodeRow kCodeRows[] = {
    {{"Max health and armor", "Здоровье и броня", "生命值和护甲全满"}, "HEALTH_ARMOR", CheatText::kCodeOnceHelp},
    {{"Recharge special ability", "Зарядить способность", "补满特殊能力"}, "ABILITY", CheatText::kCodeOnceHelp},
    {{"Parachute", "Парашют", "降落伞"}, "PARACHUTE", CheatText::kCodeOnceHelp},
    {{"Super jump", "Суперпрыжок", "超级跳跃"}, "SUPER_JUMP", CheatText::kCodeSwitchHelp},
    {{"Fast run", "Быстрый бег", "快速奔跑"}, "FAST_RUN", CheatText::kCodeSwitchHelp},
    {{"Fast swim", "Быстрое плавание", "快速游泳"}, "FAST_SWIM", CheatText::kCodeSwitchHelp},
    {{"Invincible for 5 minutes", "Бессмертие на 5 минут", "无敌 5 分钟"}, "INVINCIBILITY", CheatText::kCodeSwitchHelp},
    {{"Explosive ammo", "Взрывные пули", "爆炸子弹"}, "EXPLOSIVE_AMMO", CheatText::kCodeSwitchHelp},
    {{"Flaming bullets", "Огненные пули", "燃烧子弹"}, "FLAMING_BULLETS", CheatText::kCodeSwitchHelp},
    {{"Explosive melee", "Взрывные удары", "爆炸拳脚"}, "EXPLOSIVE_MELEE", CheatText::kCodeSwitchHelp},
    {{"Slow motion aim", "Замедление при прицеливании", "瞄准时慢动作"}, "SLOWMO_AIM", CheatText::kCodeSlowHelp},
    {{"Slow motion", "Замедление", "慢动作"}, "SLOWMO", CheatText::kCodeSlowHelp},
    {{"Moon gravity", "Лунная гравитация", "月球重力"}, "MOON_GRAVITY", CheatText::kCodeBlindHelp},
    {{"Slidey cars", "Скользкие машины", "车辆打滑"}, "SLIDEY_CARS", CheatText::kCodeSwitchHelp},
    {{"Drunk mode", "Опьянение", "醉酒模式"}, "DRUNK", CheatText::kCodeSwitchHelp},
    {{"Skyfall", "Падение с неба", "从天而降"}, "SKYFALL", CheatText::kCodeOnceHelp},
    {{"Change the weather", "Сменить погоду", "改变天气"}, "WEATHER", CheatText::kCodeOnceHelp},
};

struct View {
  Page page = Page::kMain;
  int row = 0, main_row = 0;
  std::optional<int> jump;
  Clock::time_point opened{};
  std::map<Page, std::string> chosen;
};

struct Menu {
  std::vector<Setting>& rows;
  const State& state;
  int language;

  const char* Text(CheatText text) const { return TextOf(text, language); }
};

std::mutex g_mutex;
std::deque<std::string> g_commands;
View g_view;
rex::ui::WindowInputListener* g_input = nullptr;

const List* ListOf(Page page) {
  const auto list = std::find_if(std::begin(kLists), std::end(kLists), [&](const List& l) { return l.page == page; });
  return list == std::end(kLists) ? nullptr : &*list;
}

int IndexOf(const List& list, std::string_view command) {
  int index = 0;
  for (const Group& group : list.groups)
    for (const Item& item : group.items) {
      if (item.command == command) return index;
      ++index;
    }
  return 0;
}

const char* LabelOf(const List& list, std::string_view command, int language) {
  for (const Group& group : list.groups)
    for (const Item& item : group.items)
      if (item.command == command) return In(language, item.label);
  return "";
}

size_t GroupAt(const List& list, int row) {
  size_t group = 0;
  for (int left = row; group + 1 < list.groups.size() && left >= int(list.groups[group].items.size()); ++group)
    left -= int(list.groups[group].items.size());
  return group;
}

int GroupStart(const List& list, size_t group) {
  int start = 0;
  for (size_t before = 0; before < group; ++before) start += int(list.groups[before].items.size());
  return start;
}

std::string Keys(const Menu& menu, std::initializer_list<std::string> own) {
  std::string keys = TextOf(ModText::kKeyChoose, menu.language);
  for (const std::string& key : own) keys += key.empty() ? "" : kKeyGap + key;
  return keys;
}

std::string MainKeys(const Menu& menu, std::initializer_list<std::string> own) {
  return Keys(menu, own) + kKeyGap + TextOf(ModText::kKeyTabs, menu.language) + kKeyGap +
         TextOf(ModText::kKeyClose, menu.language);
}

std::string PageKeys(const Menu& menu, std::initializer_list<std::string> own) {
  if (g_view.page == Page::kMain) return MainKeys(menu, own);
  return Keys(menu, own) + kKeyGap + MenuKey(MenuButton(false), menu.Text(CheatText::kKeyBack));
}

std::string ConfirmKey(const Menu& menu, CheatText text) { return MenuKey(MenuButton(true), menu.Text(text)); }

const char* WaitText(const Menu& menu) {
  if (Clock::now() - std::max(menu.state.at, g_view.opened) > std::chrono::seconds(1))
    return TextOf(ModText::kLoadingHelp, menu.language);
  if (menu.state.paused) return TextOf(ModText::kPauseHelp, menu.language);
  return "";
}

Setting MakeRow(const Menu& menu, std::string label, std::string key, std::string help) {
  Setting row;
  row.label = std::move(label);
  row.key = std::move(key);
  row.help = std::move(help);
  row.action = true;
  row.always_in_file = false;
  row.choices.push_back({"", "", ""});
  row.keys = PageKeys(menu, {});
  if (g_view.page != Page::kMain) row.buttons.push_back({"B", std::string(kListCommand) + "main"});
  return row;
}

Setting MakeRow(const Menu& menu, CheatText label, std::string key, CheatText help) {
  return MakeRow(menu, menu.Text(label), std::move(key), menu.Text(help));
}

void SetValue(Setting& row, std::string value) { row.choices.front().label = std::move(value); }

void SetSteps(Setting& row, std::string back, const std::string& value, std::string forward) {
  row.choices = {{value, std::move(back), ""}, {value, "", ""}, {value, std::move(forward), ""}};
  row.value = 1;
  row.instant = true;
}

void WarnOfCode(const Menu& menu, Setting& row) {
  row.warning = menu.Text(menu.state.achievements_off ? CheatText::kCodeWarningUsed : CheatText::kCodeWarning);
}

Refusal RefusalOf(const State& state, std::string_view command) {
  const size_t space = command.find(' ');
  const std::string_view word = command.substr(0, space);
  const auto refusal = state.refusals.find(word == "code" ? command.substr(space + 1) : word);
  return refusal == state.refusals.end() ? Refusal::kNone : refusal->second;
}

bool Refuse(const Menu& menu, Setting& row, std::string_view command) {
  const Refusal refusal = RefusalOf(menu.state, command);
  if (refusal == Refusal::kNone) return false;
  SetValue(row, menu.Text(CheatText::kDenied));
  row.help = menu.Text(refusal == Refusal::kMission ? CheatText::kMissionHelp
                       : refusal == Refusal::kPhone ? CheatText::kPhoneHelp
                                                    : CheatText::kNotNowHelp);
  row.warn = row.dim = true;
  return true;
}

void SetConfirm(const Menu& menu, Setting& row, const std::string& command, CheatText key) {
  row.buttons.push_back({"A", command});
  row.keys = PageKeys(menu, {ConfirmKey(menu, key)});
}

void SetSwitch(const Menu& menu, Setting& row, bool on, const std::string& command) {
  SetSteps(row, command, menu.Text(on ? CheatText::kOn : CheatText::kOff), command);
  row.buttons.push_back({"A", command});
  row.keys = PageKeys(menu, {TextOf(ModText::kKeySwitch, menu.language)});
}

void AddToggle(const Menu& menu, CheatText label, const char* key, CheatText help, const std::string& command) {
  Setting row = MakeRow(menu, label, key, help);
  const bool on = gtav::cheats::ToggleOn(command);
  if (on || !Refuse(menu, row, command)) SetSwitch(menu, row, on, command + (on ? " 0" : " 1"));
  menu.rows.push_back(std::move(row));
}

void AddAction(const Menu& menu, CheatText label, const char* key, CheatText help, const std::string& command,
               const std::string& value = {}) {
  Setting row = MakeRow(menu, label, key, help);
  if (!Refuse(menu, row, command)) {
    SetValue(row, value);
    SetConfirm(menu, row, command, CheatText::kKeyDo);
  }
  menu.rows.push_back(std::move(row));
}

void AddWeapons(const Menu& menu) {
  Setting row = MakeRow(menu, CheatText::kWeapons, "gtav_cheat_weapons", CheatText::kWeaponsHelp);
  if (!Refuse(menu, row, "code WEAPONS")) SetConfirm(menu, row, "code WEAPONS", CheatText::kKeyDo);
  WarnOfCode(menu, row);
  menu.rows.push_back(std::move(row));
}

void AddListRow(const Menu& menu, CheatText label, const List& list, const std::string& value, std::string_view command) {
  Setting row = MakeRow(menu, label, list.key, list.help);
  row.opens = true;
  if (!Refuse(menu, row, command)) {
    SetValue(row, value);
    SetConfirm(menu, row, std::string(kListCommand) + list.name, CheatText::kKeyOpen);
  }
  if (list.page == Page::kPeople && !menu.state.character.empty()) {
    row.buttons.push_back({"X", "hero"});
    row.keys = MainKeys(menu, {ConfirmKey(menu, CheatText::kKeyOpen), MenuKey("X", menu.Text(CheatText::kKeyHero))});
  }
  menu.rows.push_back(std::move(row));
}

void AddMarker(const Menu& menu) {
  Setting row = MakeRow(menu, CheatText::kMarker, "gtav_cheat_waypoint", CheatText::kMarkerHelp);
  if (!Refuse(menu, row, "waypoint")) {
    if (menu.state.marker) {
      SetConfirm(menu, row, "waypoint", CheatText::kKeyGo);
    } else {
      SetValue(row, menu.Text(CheatText::kNoMarker));
      row.help = menu.Text(CheatText::kNoMarkerHelp);
      row.dim = true;
    }
  }
  menu.rows.push_back(std::move(row));
}

const char* PersonName(const Menu& menu) {
  constexpr CheatText kHeroes[] = {CheatText::kMichael, CheatText::kFranklin, CheatText::kTrevor};
  if (!menu.state.character.empty())
    return LabelOf(*ListOf(Page::kPeople), "character " + menu.state.character, menu.language);
  return menu.state.hero < 0 ? "" : menu.Text(kHeroes[menu.state.hero]);
}

void AddWeather(const Menu& menu) {
  Setting row = MakeRow(menu, CheatText::kWeather, "gtav_cheat_weather", CheatText::kWeatherHelp);
  if (!Refuse(menu, row, "weather")) {
    const std::span<const Item> all = gtav::cheats::kWeathers;
    const std::string forced = "weather " + menu.state.weather;
    const auto now = std::find_if(all.begin(), all.end(), [&](const Item& item) { return item.command == forced; });
    const size_t index = now == all.end() ? 0 : size_t(now - all.begin());
    SetSteps(row, all[(index + all.size() - 1) % all.size()].command, In(menu.language, all[index].label),
             all[(index + 1) % all.size()].command);
    row.keys = MainKeys(menu, {menu.Text(CheatText::kKeyChange)});
  }
  menu.rows.push_back(std::move(row));
}

void AddTime(const Menu& menu) {
  Setting row = MakeRow(menu, CheatText::kTime, "gtav_cheat_time", CheatText::kTimeHelp);
  if (!Refuse(menu, row, "hour") && menu.state.at != Clock::time_point{}) {
    const int hour = menu.state.hour, minute = menu.state.minute, step = hour / 3 * 3;
    const int back = hour != step || minute ? step : (step + 21) % 24;
    SetSteps(row, fmt::format("hour {}", back), fmt::format("{:02}:{:02}", hour, minute),
             fmt::format("hour {}", (step + 3) % 24));
    row.keys = MainKeys(menu, {menu.Text(CheatText::kKeyChange)});
  }
  menu.rows.push_back(std::move(row));
}

void AddRestRow(const Menu& menu) {
  Setting row = MakeRow(menu, CheatText::kRest, "gtav_cheat_rest", CheatText::kRestHelp);
  row.opens = true;
  SetConfirm(menu, row, std::string(kListCommand) + "rest", CheatText::kKeyOpen);
  menu.rows.push_back(std::move(row));
}

void AddTestRow(const Menu& menu, Words label, const char* key, std::span<const Item> items) {
  Setting row = MakeRow(menu, In(menu.language, label), key,
                        In(menu.language, {"Test builds: the run is not marked as a cheat",
                                           "Тестовые сборки: читом не отмечается", "测试版：不会记为作弊"}));
  row.choices.clear();
  for (const Item& item : items) row.choices.push_back({In(menu.language, item.label), item.command, ""});
  row.keys.clear();
  menu.rows.push_back(std::move(row));
}

void AddMain(const Menu& menu) {
  static constexpr Item kPlaceToLog[] = {{{"Write", "Записать", "写入"}, "pos"}};
  const List &vehicles = *ListOf(Page::kVehicles), &places = *ListOf(Page::kPlaces), &people = *ListOf(Page::kPeople);
  const auto chosen = [&](const List& list) { return LabelOf(list, g_view.chosen[list.page], menu.language); };
  AddToggle(menu, CheatText::kGod, "gtav_cheat_god", CheatText::kGodHelp, "god");
  AddWeapons(menu);
  AddAction(menu, CheatText::kClearWanted, "gtav_cheat_wanted", CheatText::kClearWantedHelp, "wanted",
            In(menu.language, gtav::cheats::kStarWords[menu.state.stars]));
  AddListRow(menu, CheatText::kVehicles, vehicles, chosen(vehicles), "spawn");
  AddMarker(menu);
  AddListRow(menu, CheatText::kPlaces, places, chosen(places), "go");
  AddListRow(menu, CheatText::kPeople, people, PersonName(menu), "character");
  AddWeather(menu);
  AddTime(menu);
  AddToggle(menu, CheatText::kNeverWanted, "gtav_cheat_never_wanted", CheatText::kNeverWantedHelp, "neverwanted");
  AddToggle(menu, CheatText::kAmmo, "gtav_cheat_ammo", CheatText::kAmmoHelp, "ammo");
  AddRestRow(menu);
  AddAction(menu, CheatText::kAllOff, "gtav_cheat_off", CheatText::kAllOffHelp, "off",
            fmt::format(fmt::runtime(menu.Text(CheatText::kThingsOn)), gtav::cheats::ThingsOn(menu.state)));
  if (!REXCVAR_GET(gtav_debug_menu)) return;
  AddTestRow(menu, {"Test: places", "Проверка: точки", "测试：地点"}, "gtav_cheat_test_tp", gtav::cheats::kTestPlaces);
  AddTestRow(menu, {"Test: place to the log", "Проверка: место в журнал", "测试：把位置写入日志"}, "gtav_cheat_test_pos",
             kPlaceToLog);
}

void AddMoney(const Menu& menu, CheatText label, const char* key, const std::string& command) {
  if (menu.state.character.empty()) return AddAction(menu, label, key, CheatText::kMoneyHelp, command);
  Setting row = MakeRow(menu, label, key, CheatText::kNoMoneyHelp);
  SetValue(row, menu.Text(CheatText::kDenied));
  row.warn = row.dim = true;
  menu.rows.push_back(std::move(row));
}

void AddRepair(const Menu& menu) {
  if (menu.state.in_vehicle)
    return AddAction(menu, CheatText::kRepair, "gtav_cheat_vehicle", CheatText::kRepairHelp, "repair");
  Setting row = MakeRow(menu, CheatText::kRepair, "gtav_cheat_vehicle", CheatText::kRepairHelp);
  SetValue(row, menu.Text(CheatText::kNoCar));
  row.dim = true;
  menu.rows.push_back(std::move(row));
}

void AddStars(const Menu& menu) {
  Setting row = MakeRow(menu, CheatText::kStars, "gtav_cheat_stars", CheatText::kStarsHelp);
  if (!Refuse(menu, row, "code WANTED_UP")) {
    SetSteps(row, "code WANTED_DOWN", In(menu.language, gtav::cheats::kStarWords[menu.state.stars]), "code WANTED_UP");
    row.keys = PageKeys(menu, {menu.Text(CheatText::kKeyLessMore)});
  }
  WarnOfCode(menu, row);
  menu.rows.push_back(std::move(row));
}

void AddCode(const Menu& menu, const CodeRow& code) {
  const std::string command = std::string("code ") + code.name;
  const bool on = gtav::cheats::CodeOn(menu.state, code.name);
  Setting row = MakeRow(menu, In(menu.language, code.label), std::string("gtav_cheat_code_") + code.name, menu.Text(code.help));
  if (on || !Refuse(menu, row, command)) {
    if (code.help == CheatText::kCodeSwitchHelp || code.help == CheatText::kCodeSlowHelp)
      SetSwitch(menu, row, on, command);
    else
      SetConfirm(menu, row, command, CheatText::kKeyDo);
  }
  WarnOfCode(menu, row);
  menu.rows.push_back(std::move(row));
}

void AddRest(const Menu& menu) {
  AddMoney(menu, CheatText::kMoneySmall, "gtav_cheat_money", "money 100000");
  AddMoney(menu, CheatText::kMoneyBig, "gtav_cheat_money_big", "money 1000000");
  AddRepair(menu);
  AddToggle(menu, CheatText::kStopClock, "gtav_cheat_freeze_time", CheatText::kStopClockHelp, "freezetime");
  AddStars(menu);
  for (const CodeRow& code : kCodeRows) AddCode(menu, code);
}

void AddItem(const Menu& menu, const List& list, const Item& item) {
  const std::string command = item.command;
  const bool people = list.page == Page::kPeople, code = command.starts_with("code ");
  const bool chosen = command == (people ? "character " + menu.state.character : g_view.chosen[list.page]);
  Setting row = MakeRow(menu, In(menu.language, item.label), std::string(list.key) + " " + command, menu.Text(list.help));
  if (code) row.help = menu.Text(CheatText::kCodeCarHelp);
  if (command == "car") row.help = menu.Text(CheatText::kNearestHelp);
  if (people && chosen) row.help = fmt::format(fmt::runtime(menu.Text(CheatText::kPeopleAgainHelp)), MenuButton(true));
  const bool refused = Refuse(menu, row, command);
  SetValue(row, chosen ? menu.Text(list.chosen) : "");
  if (code) WarnOfCode(menu, row);
  row.buttons.push_back({"Left", std::string(kListCommand) + "previous"});
  row.buttons.push_back({"Right", std::string(kListCommand) + "next"});
  if (!refused) row.buttons.push_back({"A", command});
  const bool hero = people && !menu.state.character.empty();
  if (hero) row.buttons.push_back({"X", "hero"});
  row.keys = PageKeys(menu, {menu.Text(CheatText::kKeyGroup), refused ? "" : ConfirmKey(menu, list.take),
                             hero ? MenuKey("X", menu.Text(CheatText::kKeyHero)) : ""});
  menu.rows.push_back(std::move(row));
}

bool AsksGame(const Setting& row) {
  return row.choices.size() > 1 || std::any_of(row.buttons.begin(), row.buttons.end(), [](const auto& button) {
           return !button.raw.starts_with(kListCommand);
         });
}

void SayWait(const Menu& menu) {
  const std::string wait = WaitText(menu);
  if (wait.empty()) return;
  for (Setting& row : menu.rows) {
    if (!AsksGame(row)) continue;
    row.help.clear();
    row.warning += (row.warning.empty() ? "" : "\n") + wait;
  }
}

void AddOffOnline(const Menu& menu) {
  menu.rows.push_back(MakeRow(menu, In(menu.language, gtav::cheats::kOffOnline), "gtav_cheats_off_online",
                              In(menu.language, {"They work in the story", "Они работают в сюжете", "作弊只能在故事模式中使用"})));
}

void GoTo(Page page, int row) {
  if (g_view.page == Page::kMain) g_view.main_row = g_view.row;
  g_view.page = page;
  g_view.jump = row;
}

bool Rows(std::vector<Setting>& rows, int language, blur::GameMenuTab& tab) {
  const State state = gtav::cheats::Now();
  const Menu menu{rows, state, language};
  const bool online = gtav::online::Now();
  if (tab.opened) g_view.opened = Clock::now();
  if ((tab.opened || online) && g_view.page != Page::kMain) GoTo(Page::kMain, g_view.main_row);
  g_view.row = tab.row = g_view.jump.value_or(tab.row);
  g_view.jump.reset();
  rows.clear();
  tab.name = menu.Text(CheatText::kTab);
  tab.title.clear();
  tab.keys = MainKeys(menu, {menu.Text(CheatText::kKeyChange), ConfirmKey(menu, CheatText::kKeyDo)});
  if (online) {
    AddOffOnline(menu);
  } else if (g_view.page == Page::kMain) {
    AddMain(menu);
  } else if (g_view.page == Page::kRest) {
    tab.title = menu.Text(CheatText::kRestTitle);
    AddRest(menu);
  } else {
    const List& list = *ListOf(g_view.page);
    tab.title = In(language, list.groups[GroupAt(list, g_view.row)].title);
    for (const Group& group : list.groups)
      for (const Item& item : group.items) AddItem(menu, list, item);
  }
  SayWait(menu);
  return true;
}

void Navigate(std::string_view where) {
  if (where == "main") return GoTo(Page::kMain, g_view.main_row);
  if (where == "rest") return GoTo(Page::kRest, 0);
  if (const List* list = ListOf(g_view.page)) {
    const size_t groups = list->groups.size(), step = where == "next" ? 1 : groups - 1;
    g_view.jump = GroupStart(*list, (GroupAt(*list, g_view.row) + step) % groups);
    return;
  }
  const auto list = std::find_if(std::begin(kLists), std::end(kLists), [&](const List& l) { return l.name == where; });
  const std::string character = gtav::cheats::Now().character;
  const bool worn = list->page == Page::kPeople && !character.empty();
  GoTo(list->page, IndexOf(*list, worn ? "character " + character : g_view.chosen[list->page]));
}

void Queue(const std::string& command) {
  if (GtavModsCommand(command)) return;
  if (command.starts_with(kListCommand)) return Navigate(std::string_view(command).substr(kListCommand.size()));
  if (ListOf(g_view.page) && command != "hero") g_view.chosen[g_view.page] = command;
  std::lock_guard lock(g_mutex);
  if (std::find(g_commands.begin(), g_commands.end(), command) != g_commands.end()) return;
  g_commands.push_back(command);
  REXLOG_INFO("[cheat menu] {}", command);
}

std::string Glyphs(int language) {
  std::string texts = GtavModsMenuGlyphs(language);
  for (size_t text = 0; text < size_t(CheatText::kCount); ++text) texts += TextOf(CheatText(text), language);
  for (const Words& stars : gtav::cheats::kStarWords) texts += In(language, stars);
  for (const CodeRow& code : kCodeRows) texts += In(language, code.label);
  for (const List& list : kLists)
    for (const Group& group : list.groups) {
      texts += In(language, group.title);
      for (const Item& item : group.items) texts += In(language, item.label);
    }
  for (const Item& item : gtav::cheats::kWeathers) texts += In(language, item.label);
  for (const Item& item : gtav::cheats::kTestPlaces) texts += In(language, item.label);
  return texts + In(language, gtav::cheats::kOffOnline);
}

rex::ui::VirtualKey KeyOf(const std::string& name) {
  using rex::ui::VirtualKey;
  if (name == "F8") return VirtualKey::kF8;
  if (name == "UP") return VirtualKey::kUp;
  if (name == "DOWN") return VirtualKey::kDown;
  if (name == "LEFT") return VirtualKey::kLeft;
  if (name == "RIGHT") return VirtualKey::kRight;
  if (name == "ENTER") return VirtualKey::kReturn;
  if (name == "ESCAPE") return VirtualKey::kEscape;
  if (name == "BACK") return VirtualKey::kBack;
  if (name == "X") return VirtualKey::kX;
  if (name == "PAGEUP") return VirtualKey::kPrior;
  if (name == "PAGEDOWN") return VirtualKey::kNext;
  return VirtualKey::kNone;
}

}  // namespace

void GtavInstallCheatMenu(rex::ui::ImGuiDrawer* drawer) {
  g_input = drawer;
#if REX_PLATFORM_SWITCH
  rex::ui::nx::SetUiConfirmByPosition(gtav::menu::ButtonsByPosition() && !gtav::menu::SwapMenuAcceptCancel());
#endif
}

void GtavSetCheatMenuRows() {
  blur::SetGameMenuTab(Rows);
  blur::SetGameMenuCommand(Queue);
  blur::SetGameMenuGlyphs(Glyphs);
  GtavInstallModsMenu();
}

std::string GtavMenuCommand() {
  std::lock_guard lock(g_mutex);
  return g_commands.empty() ? std::string() : g_commands.front();
}

void GtavDropMenuCommand() {
  std::lock_guard lock(g_mutex);
  g_commands.pop_front();
}

void GtavMenuKey(const std::string& name) {
  const rex::ui::VirtualKey key = KeyOf(name);
  rex::ui::WindowedAppContext* app = rex::Runtime::instance()->app_context();
  if (key == rex::ui::VirtualKey::kNone || !app || !g_input)
    return;
  app->CallInUIThread([key] {
    rex::ui::KeyEvent down(nullptr, key, 1, false, false, false, false, false);
    if (!rex::ui::ProcessKeyEvent(down))
      g_input->OnKeyDown(down);
    rex::ui::KeyEvent up(nullptr, key, 1, true, false, false, false, false);
    g_input->OnKeyUp(up);
  });
}
