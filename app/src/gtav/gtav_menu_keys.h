#pragma once

#include "menu/switch_buttons.h"

#include <fmt/format.h>

#include <string>

namespace gtav::menu {

inline constexpr const char* kKeyGap = "   ";

inline const char* MenuButton(bool confirm) {
  const bool swapped = ButtonsByPosition() && !SwapMenuAcceptCancel();
  return confirm != swapped ? "A" : "B";
}

inline std::string MenuKey(const char* button, const char* text) { return fmt::format("{}: {}", button, text); }

}  // namespace gtav::menu
