#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace gtav::menu {

std::optional<std::vector<uint8_t>> SwitchButtonsMovie(std::span<const uint8_t> gfx);

}  // namespace gtav::menu
