#pragma once

#include <cstdint>

namespace gtav::menu {

struct PictureLevel {
  uint8_t* blocks = nullptr;
  uint32_t row_pitch = 0;
  uint32_t blocks_w = 0;
  uint32_t blocks_h = 0;
};

bool SwitchControllerCandidate(uint32_t width, uint32_t height);
void DrawSwitchController(const PictureLevel* levels, uint32_t count);

}  // namespace gtav::menu
