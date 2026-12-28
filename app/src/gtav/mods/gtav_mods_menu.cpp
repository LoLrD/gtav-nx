#include "gtav_mods_menu.h"

#include "../../game_menu.h"
#include "../menu/switch_buttons.h"
#include "../online/online.h"
#include "gtav_mods.h"
#include "gtav_mods_text.h"

#include <fmt/format.h>

#include <initializer_list>
#include <sstream>
#include <vector>

namespace {

using gtav::mods::kNoShortcut;
using gtav::mods::ModInfo;
using gtav::mods::ModText;
using gtav::mods::Request;
using gtav::mods::Status;
using gtav::mods::TextOf;
using gtav::mods::Delay;
using Setting = blur::GameMenuDialog::Setting;

constexpr const char* kPrefix = "mod ";
constexpr const char* kKeyGap = "   ";

struct Direction {
  const char* name;
  ModText text;
};

constexpr Direction kDirections[] = {
    {"Up", ModText::kUp}, {"Down", ModText::kDown}, {"Left", ModText::kLeft}, {"Right", ModText::kRight}};

const char* Button(bool confirm) {
  const bool swapped = gtav::menu::ButtonsByPosition() && !gtav::menu::SwapMenuAcceptCancel();
  return confirm != swapped ? "A" : "B";
}

std::string Key(const char* button, ModText text, int language) { return fmt::format("{}: {}", button, TextOf(text, language)); }

std::string Keys(int language, std::initializer_list<std::string> own) {
  std::string keys;
  for (const std::string& key : own) keys += key.empty() ? "" : key + kKeyGap;
  return keys + TextOf(ModText::kKeyTabs, language) + kKeyGap + TextOf(ModText::kKeyClose, language);
}

std::string Command(const char* word, const std::string& id) { return fmt::format("{}{} {}", kPrefix, word, id); }

std::string ShortcutCommand(const std::string& id, const std::string& buttons) {
  return fmt::format("{}shortcut {}\t{}", kPrefix, id, buttons);
}

Setting Row(std::string label, std::string key, std::string help) {
  Setting row;
  row.label = std::move(label);
  row.key = std::move(key);
  row.help = std::move(help);
  row.action = true;
  row.always_in_file = false;
  return row;
}

bool Asleep(const ModInfo& mod) { return mod.status == Status::kOff || mod.status == Status::kCrashed; }

ModText StateText(Status status) {
  switch (status) {
    case Status::kOff: return ModText::kOff;
    case Status::kCrashed: return ModText::kCrash;
    case Status::kStopped: return ModText::kError;
    case Status::kBlocked: return ModText::kNeeds;
    case Status::kRunning:
    case Status::kFinished: return ModText::kOn;
  }
  return ModText::kOn;
}

const char* DelayText(Delay delay, int language) {
  return TextOf(delay == Delay::kPause ? ModText::kPauseHelp : ModText::kLoadingHelp, language);
}

std::string ShortcutHelp(const std::string& shortcut, int language) {
  for (const Direction& direction : kDirections)
    if (shortcut.ends_with(std::string("+ ") + direction.name))
      return "\n" + fmt::format(fmt::runtime(TextOf(ModText::kShortcutHelp, language)), shortcut[0], TextOf(direction.text, language)) + ".";
  return {};
}

std::string Help(const ModInfo& mod, int language) {
  if (mod.delay != Delay::kNone) return DelayText(mod.delay, language);
  switch (mod.status) {
    case Status::kStopped: return fmt::format(fmt::runtime(TextOf(ModText::kErrorHelp, language)), Button(true), mod.error);
    case Status::kCrashed: return fmt::format(fmt::runtime(TextOf(ModText::kCrashHelp, language)), mod.error);
    case Status::kBlocked:
      if (mod.newer) return TextOf(ModText::kNewerHelp, language);
      return fmt::format(fmt::runtime(TextOf(ModText::kNeedsHelp, language)), mod.error);
    default: return mod.description + (mod.has_menu ? ShortcutHelp(mod.shortcut, language) : std::string());
  }
}

std::string AddConfirm(Setting& row, const ModInfo& mod, int language) {
  if (Asleep(mod)) {
    row.buttons.push_back({"A", Command("on", mod.id)});
    return Key(Button(true), ModText::kKeyTurnOn, language);
  }
  if (mod.status == Status::kStopped) {
    row.buttons.push_back({"A", Command("restart", mod.id)});
    return Key(Button(true), ModText::kKeyAgain, language);
  }
  if (!mod.has_menu) return {};
  row.buttons.push_back({"A", Command("menu", mod.id), !gtav::mods::Paused()});
  return Key(Button(true), ModText::kKeyMenu, language);
}

Setting ModRow(const ModInfo& mod, int language) {
  Setting row = Row(mod.title, "gtav_mod_" + mod.id, Help(mod, language));
  const char* const state = TextOf(StateText(mod.status), language);
  const bool asleep = Asleep(mod);
  row.instant = true;
  row.warn = mod.delay != Delay::kNone || mod.status == Status::kCrashed || mod.status == Status::kStopped;
  row.choices.push_back({asleep ? state : TextOf(ModText::kOff, language), Command("off", mod.id), ""});
  row.choices.push_back({asleep ? TextOf(ModText::kOn, language) : state, Command("on", mod.id), ""});
  row.value = asleep ? 0 : 1;
  const std::string confirm = AddConfirm(row, mod, language);
  std::string shortcut;
  if (mod.has_menu) {
    row.buttons.push_back({"X", "", false, true});
    shortcut = Key("X", ModText::kKeyShortcut, language);
  }
  row.keys = Keys(language, {TextOf(ModText::kKeyChoose, language), TextOf(ModText::kKeySwitch, language), confirm, shortcut});
  return row;
}

Setting ShortcutRow(const ModInfo& mod, int language) {
  Setting row = Row(mod.title, "gtav_mod_" + mod.id, TextOf(ModText::kPressHelp, language));
  row.only_buttons = true;
  row.choices.push_back({TextOf(ModText::kPressNow, language), "", ""});
  row.buttons.push_back({"B", ""});
  row.buttons.push_back({"X", ShortcutCommand(mod.id, kNoShortcut)});
  for (const char held : {'L', 'R'})
    for (const Direction& direction : kDirections)
      row.buttons.push_back({fmt::format("{}+{}", held, direction.name),
                             ShortcutCommand(mod.id, fmt::format("{}B + {}", held, direction.name))});
  row.keys = Key(Button(false), ModText::kKeyCancel, language) + kKeyGap + Key("X", ModText::kKeyRemove, language);
  return row;
}

Setting ReloadRow(int language) {
  const Delay delay = gtav::mods::ReloadDelay();
  Setting row = Row(TextOf(ModText::kReload, language), "gtav_mods_reload",
                    delay == Delay::kNone ? TextOf(ModText::kReloadHelp, language) : DelayText(delay, language));
  row.warn = delay != Delay::kNone;
  row.choices.push_back({"", "", ""});
  row.buttons.push_back({"A", std::string(kPrefix) + "reload"});
  row.keys = Keys(language, {TextOf(ModText::kKeyChoose, language), Key(Button(true), ModText::kKeyReload, language)});
  return row;
}

bool Rows(std::vector<Setting>& rows, int language, blur::GameMenuTab& tab) {
  if (!gtav::mods::g_present) return false;
  tab.name = TextOf(ModText::kTab, language);
  tab.keys = Keys(language, {});
  rows.clear();
  if (gtav::online::Now()) {
    rows.push_back(Row(TextOf(ModText::kOffOnline, language), "gtav_mods_off_online", TextOf(ModText::kOffOnlineHelp, language)));
    rows.back().choices.push_back({"", "", ""});
    return true;
  }
  for (const ModInfo& mod : gtav::mods::List())
    rows.push_back(tab.waiting_row == "gtav_mod_" + mod.id ? ShortcutRow(mod, language) : ModRow(mod, language));
  rows.push_back(ReloadRow(language));
  return true;
}

std::string Glyphs(int language) {
  std::string texts = gtav::mods::Titles();
  for (size_t text = 0; text < size_t(ModText::kCount); ++text) texts += TextOf(ModText(text), language);
  return texts;
}

}  // namespace

void GtavInstallModsMenu() {
  blur::SetGameMenuExtraTab(Rows);
  blur::SetGameMenuGlyphs(Glyphs);
}

bool GtavModsCommand(const std::string& command) {
  if (!command.starts_with(kPrefix)) return false;
  if (gtav::online::Now()) return true;
  std::istringstream in(command.substr(std::string_view(kPrefix).size()));
  std::string word, id, value;
  in >> word >> std::ws;
  std::getline(in, id, '\t');
  std::getline(in, value);
  if (word == "reload") gtav::mods::Ask(Request::kReload);
  else if (word == "on") gtav::mods::Ask(Request::kTurnOn, id);
  else if (word == "off") gtav::mods::Ask(Request::kTurnOff, id);
  else if (word == "restart") gtav::mods::Ask(Request::kRestart, id);
  else if (word == "menu") gtav::mods::Ask(Request::kOpenMenu, id);
  else if (word == "shortcut") gtav::mods::Ask(Request::kShortcut, id, value);
  return true;
}
