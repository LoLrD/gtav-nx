#include "gtav_debug_menu.h"

#include "game_menu.h"

#include <rex/cvar.h>
#include <rex/logging.h>

#include <deque>
#include <mutex>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_debug_menu, false, "GTAV",
                    "Test builds: debug rows on the game menu's Settings tab (weather, time, teleport, car, health, "
                    "the place to the log), run on the script thread");

namespace {

using Setting = blur::GameMenuDialog::Setting;
using Items = std::vector<std::pair<std::string, std::string>>;

std::mutex g_mutex;
std::deque<std::string> g_commands;

Setting Row(std::string label, std::string key, const Items& items, bool on_close = false) {
  Setting s;
  s.label = std::move(label);
  s.key = std::move(key);
  s.help = "Отладка: команда выполняется сразу, в файл настроек не пишется";
  s.action = true;
  s.always_in_file = false;
  s.apply_on_close = on_close;
  s.choices.push_back({"—", "", ""});
  for (const auto& [label_text, command] : items)
    s.choices.push_back({label_text, command, ""});
  return s;
}

void Rows(std::vector<Setting>& rows, int, const std::string&) {
  if (!REXCVAR_GET(gtav_debug_menu))
    return;
  rows.push_back(Row("Отладка: погода", "gtav_debug_menu_weather",
                     {{"Ясно", "weather EXTRASUNNY"},
                      {"Облачно", "weather CLOUDS"},
                      {"Пасмурно", "weather OVERCAST"},
                      {"Дождь", "weather RAIN"},
                      {"Гроза", "weather THUNDER"},
                      {"Туман", "weather FOGGY"},
                      {"Смог", "weather SMOG"},
                      {"Снег", "weather SNOW"},
                      {"Лёгкий снег", "weather SNOWLIGHT"},
                      {"Метель", "weather BLIZZARD"},
                      {"Рождество", "weather XMAS"}}));
  rows.push_back(Row("Отладка: время", "gtav_debug_menu_time",
                     {{"03:00", "time 3"},
                      {"06:00", "time 6"},
                      {"09:00", "time 9"},
                      {"13:00", "time 13"},
                      {"18:00", "time 18"},
                      {"20:00", "time 20"},
                      {"22:00", "time 22"},
                      {"00:00", "time 0"}}));
  rows.push_back(Row("Отладка: телепорт (при закрытии меню)", "gtav_debug_menu_tp",
                     {{"Центр, площадь", "tp 195 -933 31 351"},
                      {"Центр, дорога", "tp 229.5 -980.5 29.5 352"},
                      {"Ночная улица из замера", "tp 273.9 -1832.4 26.9 351"},
                      {"Пустыня, кусты", "tp 1747 3273 41.3 180"},
                      {"Дом Франклина, зеркало", "tp -16.5 -1437.5 31.1"},
                      {"Провода у заправки, Гроув-стрит", "tp -50 -1780 31 135"}},
                     true));
  rows.push_back(Row("Отладка: машина", "gtav_debug_menu_car", {{"Сесть в ближайшую", "car"}}));
  rows.push_back(Row("Отладка: здоровье", "gtav_debug_menu_health", {{"Полное", "health 200"}}));
  rows.push_back(Row("Отладка: место в журнал", "gtav_debug_menu_pos", {{"Записать", "pos"}}));
}

void Queue(const std::string& command) {
  std::lock_guard lock(g_mutex);
  g_commands.push_back(command);
  REXLOG_INFO("[debug menu] {}", command);
}

}  // namespace

void GtavInstallDebugMenu() {
  blur::SetGameMenuRows(Rows);
  blur::SetGameMenuCommand(Queue);
}

std::string GtavTakeMenuCommand() {
  std::lock_guard lock(g_mutex);
  if (g_commands.empty())
    return {};
  std::string command = std::move(g_commands.front());
  g_commands.pop_front();
  return command;
}
