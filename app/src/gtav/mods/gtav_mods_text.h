#pragma once

#include "../gtav_words.h"

#include <cstddef>
#include <iterator>

namespace gtav::mods {

enum class ModText : size_t {
  kTab,
  kReload,
  kReloadHelp,
  kOn,
  kOff,
  kError,
  kCrash,
  kNeeds,
  kErrorHelp,
  kCrashHelp,
  kNeedsHelp,
  kNewerHelp,
  kPauseHelp,
  kLoadingHelp,
  kShortcutHelp,
  kPressHelp,
  kPressNow,
  kUp,
  kDown,
  kLeft,
  kRight,
  kKeyChoose,
  kKeySwitch,
  kKeyMenu,
  kKeyAgain,
  kKeyTurnOn,
  kKeyReload,
  kKeyShortcut,
  kKeyCancel,
  kKeyRemove,
  kKeyTabs,
  kKeyClose,
  kOffOnline,
  kOffOnlineHelp,
  kNoticeError,
  kNoticeCrash,
  kCount
};

inline const char* TextOf(ModText text, int language_row) {
  static constexpr Words kTexts[] = {
      {"Mods", "Моды", "模组"},
      {"Reload the mods folder", "Перечитать папку модов", "重新读取模组文件夹"},
      {"Only after you change files in it. A mod the game crashed in stays off.",
       "Нужно, если вы поменяли в ней файлы. Мод, на котором игра вылетела, останется выключенным.",
       "只有更改了其中的文件后才需要。导致游戏崩溃的模组会保持关闭。"},
      {"On", "Вкл.", "开"},
      {"Off", "Выкл.", "关"},
      {"Error", "Ошибка", "错误"},
      {"Crashed", "Вылет", "崩溃"},
      {"Waiting", "Ждёт", "等待"},
      {"This mod has an error and stopped. {}: start it again. For the author: {}",
       "В моде ошибка, он остановлен. {}: запустить снова. Автору мода: {}",
       "此模组出错，已停止。{}：重新启动。给作者的信息：{}"},
      {"The game crashed in this mod, so it is off. You can turn it on again. For the author: {}",
       "На этом моде игра вылетела, поэтому он выключен. Его можно включить снова. Автору мода: {}",
       "游戏在此模组中崩溃，因此已将它关闭。您可以重新开启。给作者的信息：{}"},
      {"It needs another mod: install it or turn it on first: {}",
       "Ему нужен другой мод, сначала установите или включите его: {}", "需要另一个模组，请先安装或开启：{}"},
      {"Made for a newer version of the port", "Сделан для более новой версии порта", "为更新版本的移植版制作"},
      {"The game is paused: this will work when you leave the pause", "Игра на паузе: сработает, когда вы из неё выйдете",
       "游戏已暂停：离开暂停后生效"},
      {"This will work when the game has loaded", "Сработает, когда игра загрузится", "游戏加载完成后生效"},
      {"Its menu in the game: {} + {}", "Меню мода в игре: {} + {}", "在游戏中打开它的菜单：{} + {}"},
      {"Hold L or R and press the D-pad: these buttons will open and close the menu of this mod in the game",
       "Держите L или R и нажмите крестовину: эти кнопки будут открывать и закрывать меню мода в игре",
       "按住 L 或 R 并按方向键：这组按键将在游戏中打开和关闭此模组的菜单"},
      {"Press the buttons", "Нажмите кнопки", "请按按键"},
      {"Up", "вверх", "上"},
      {"Down", "вниз", "下"},
      {"Left", "влево", "左"},
      {"Right", "вправо", "右"},
      {"Up/Down: choose", "Вверх/вниз: выбор", "上/下：选择"},
      {"Left/Right: on or off", "Влево/вправо: вкл. или выкл.", "左/右：开或关"},
      {"its menu", "меню мода", "模组菜单"},
      {"start again", "запустить снова", "重新启动"},
      {"turn on", "включить", "开启"},
      {"reload", "перечитать", "重新读取"},
      {"set buttons", "назначить кнопки", "设置按键"},
      {"cancel", "отмена", "取消"},
      {"remove", "убрать", "清除"},
      {"L/R: tabs", "L/R: вкладки", "L/R：标签"},
      {"+: close", "+: закрыть", "+：关闭"},
      {"Mods are off in GTA Online", "В Online моды выключены", "网络游戏中已关闭模组"},
      {"They come back when you return to the story", "Включатся снова, когда вернётесь в сюжет", "回到故事模式后会重新开启"},
      {"error, see the Mods tab", "ошибка, смотрите вкладку «Моды»", "出錯，請看「模組」標籤"},
      {"crashed, see the Mods tab", "вылет, смотрите вкладку «Моды»", "當機，請看「模組」標籤"},
  };
  static_assert(std::size(kTexts) == size_t(ModText::kCount));
  return In(language_row, kTexts[size_t(text)]);
}

}  // namespace gtav::mods
