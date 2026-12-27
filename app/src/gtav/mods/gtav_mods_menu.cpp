#include "gtav_mods_menu.h"

#include "../../game_menu.h"
#include "../menu/switch_buttons.h"
#include "../online/online.h"
#include "gtav_mods.h"
#include "gtav_mods_text.h"

#include <fmt/format.h>

#include <algorithm>
#include <sstream>
#include <vector>

namespace {

using gtav::mods::ModInfo;
using gtav::mods::ModText;
using gtav::mods::Request;
using gtav::mods::Status;
using gtav::mods::TextOf;
using Setting = blur::GameMenuDialog::Setting;

constexpr const char* kPrefix = "mod ";

ModText StatusText(Status status) {
  switch (status) {
    case Status::kRunning: return ModText::kRunning;
    case Status::kOff: return ModText::kOff;
    case Status::kStopped: return ModText::kStopped;
    case Status::kCrashed: return ModText::kCrashed;
    case Status::kBlocked: return ModText::kBlocked;
    case Status::kFinished: return ModText::kFinished;
  }
  return ModText::kStopped;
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

std::string Sentence(const std::string& text) { return text.empty() || text.ends_with('.') ? text : text + "."; }

std::string Help(const ModInfo& mod, int language) {
  std::string help = TextOf(StatusText(mod.status), language);
  if (!mod.error.empty()) help += ": " + mod.error;
  if (mod.status == Status::kRunning) help += fmt::format(", {:.2f} {}", mod.frame_ms, TextOf(ModText::kPerFrame, language));
  help = Sentence(help);
  if (!mod.description.empty()) help += " " + Sentence(mod.description);
  if (!mod.author.empty()) help += " " + mod.author + (mod.version.empty() ? "" : ", " + mod.version);
  return help;
}

Setting ModRow(const ModInfo& mod, int language) {
  const std::string status = mod.status == Status::kRunning ? "" : std::string(": ") + TextOf(StatusText(mod.status), language);
  Setting row = Row(mod.title + status, "gtav_mod_" + mod.id, Help(mod, language));
  if (mod.has_menu) row.choices.push_back({TextOf(ModText::kOpenMenu, language), kPrefix + ("menu " + mod.id), "", true});
  if (mod.status == Status::kOff || mod.status == Status::kCrashed)
    row.choices.push_back({TextOf(ModText::kTurnOn, language), kPrefix + ("on " + mod.id), ""});
  else
    row.choices.push_back({TextOf(ModText::kTurnOff, language), kPrefix + ("off " + mod.id), ""});
  return row;
}

Setting ShortcutRow(const ModInfo& mod, int language) {
  Setting row = Row(mod.title + ": " + TextOf(ModText::kShortcut, language), "gtav_mod_shortcut_" + mod.id,
                    TextOf(ModText::kShortcutHelp, language));
  row.instant = true;
  const std::vector<std::string>& shortcuts = gtav::mods::Shortcuts();
  for (const std::string& shortcut : shortcuts) {
    std::string label = shortcut == shortcuts.front() ? TextOf(ModText::kNoShortcut, language) : shortcut;
    if (const size_t b = label.find("B + "); b == 1) label.erase(b, 1);
    row.choices.push_back({label, fmt::format("{}shortcut {}\t{}", kPrefix, mod.id, shortcut), ""});
  }
  const auto now = std::find(shortcuts.begin(), shortcuts.end(), mod.shortcut);
  row.value = now == shortcuts.end() ? 0 : int(now - shortcuts.begin());
  return row;
}

std::string Keys(int language) {
  std::string keys = TextOf(ModText::kKeys, language);
  if (gtav::menu::ButtonsByPosition() && !gtav::menu::SwapMenuAcceptCancel()) keys[keys.find("   A") + 3] = 'B';
  return keys;
}

bool Rows(std::vector<Setting>& rows, int language, blur::GameMenuTab& tab) {
  if (!gtav::mods::g_present) return false;
  tab = {TextOf(ModText::kTab, language), Keys(language)};
  rows.clear();
  if (gtav::online::Now()) {
    rows.push_back(Row(TextOf(ModText::kOffOnline, language), "gtav_mods_off_online", TextOf(ModText::kOffOnlineHelp, language)));
    rows.back().choices.push_back({"", "", ""});
    return true;
  }
  rows.push_back(Row(TextOf(ModText::kReload, language), "gtav_mods_reload", TextOf(ModText::kReloadHelp, language)));
  rows.back().choices.push_back({TextOf(ModText::kReloadNow, language), std::string(kPrefix) + "reload", ""});
  for (const ModInfo& mod : gtav::mods::List()) {
    rows.push_back(ModRow(mod, language));
    if (mod.has_menu) rows.push_back(ShortcutRow(mod, language));
  }
  return true;
}

}  // namespace

void GtavInstallModsMenu() { blur::SetGameMenuExtraTab(Rows); }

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
  else if (word == "menu") gtav::mods::Ask(Request::kOpenMenu, id);
  else if (word == "shortcut") gtav::mods::Ask(Request::kShortcut, id, value);
  return true;
}
