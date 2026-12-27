#pragma once

#include <cstddef>

namespace gtav::mods {

enum class ModText : size_t {
  kTab,
  kKeys,
  kReload,
  kReloadNow,
  kReloadHelp,
  kOpenMenu,
  kTurnOff,
  kTurnOn,
  kShortcut,
  kShortcutHelp,
  kNoShortcut,
  kRunning,
  kOff,
  kStopped,
  kCrashed,
  kBlocked,
  kFinished,
  kPerFrame,
  kCount
};

constexpr int kRussianRow = 6, kChineseRow = 10;

inline const char* TextOf(ModText text, int language_row) {
  static constexpr const char* kTexts[size_t(ModText::kCount)][3] = {
      {"Mods", "Моды", "模组"},
      {"Up/Down: choose   Left/Right: option   A: do it   L/R: tabs   +: close",
       "Вверх/вниз: выбор   Влево/вправо: вариант   A: выполнить   L/R: вкладки   +: закрыть",
       "上/下：选择   左/右：选项   A：执行   L/R：标签   +：关闭"},
      {"Reload mods", "Перечитать моды", "重新加载模组"},
      {"Reload", "Перечитать", "重新加载"},
      {"Reads the scripts folder again: new files, changed files and mods turned off after a crash",
       "Заново читает папку scripts: новые и изменённые файлы и моды, выключенные после вылета",
       "重新读取 scripts 文件夹：新文件、已更改的文件以及出错后关闭的模组"},
      {"Open its menu", "Открыть меню", "打开菜单"},
      {"Turn off", "Выключить", "关闭"},
      {"Turn on", "Включить", "开启"},
      {"shortcut", "сочетание", "快捷键"},
      {"Hold the first button and press the D-pad: opens and closes the menu of this mod in the game",
       "Держите первую кнопку и нажмите крестовину: открывает и закрывает меню этого мода в игре",
       "按住第一个按键并按方向键：在游戏中打开和关闭此模组的菜单"},
      {"None", "Нет", "无"},
      {"runs", "работает", "运行中"},
      {"off", "выключен", "已关闭"},
      {"stopped", "остановлен", "已停止"},
      {"turned off: the game crashed in its command", "выключен: игра вылетела на его команде", "已关闭：游戏在执行其命令时意外退出"},
      {"waits for", "ждёт", "需要"},
      {"finished", "завершён", "已完成"},
      {"ms a frame", "мс на кадр", "毫秒（每个画面）"},
  };
  const int column = language_row == kRussianRow ? 1 : language_row >= kChineseRow ? 2 : 0;
  return kTexts[size_t(text)][column];
}

}  // namespace gtav::mods
