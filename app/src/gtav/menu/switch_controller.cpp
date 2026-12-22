#include "switch_controller.h"

#include "switch_buttons.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/image_decode.h>

#include <xxhash.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <vector>

#include "switch_controller_png.h"

REXCVAR_DECLARE(bool, gtav_switch_buttons);

namespace gtav::menu {

namespace {

constexpr uint32_t kSize = 256;
constexpr uint32_t kBlockBytes = 16;
constexpr uint64_t kXboxControllerTexture = 0x85C0712BF9A621B6ull;

using Texels = std::array<std::array<uint8_t, 4>, 16>;

uint32_t LevelSize(uint32_t level) { return std::max(1u, kSize >> level); }

uint32_t LevelBlocks(uint32_t level) { return (LevelSize(level) + 3) / 4; }

std::vector<uint8_t> HalveImage(const std::vector<uint8_t>& rgba, uint32_t size) {
  const uint32_t half = size / 2;
  std::vector<uint8_t> out(size_t(half) * half * 4);
  for (uint32_t y = 0; y < half; ++y)
    for (uint32_t x = 0; x < half; ++x) {
      uint32_t sum[3] = {}, alpha = 0;
      for (uint32_t i = 0; i < 4; ++i) {
        const uint8_t* p = &rgba[(size_t(y * 2 + i / 2) * size + x * 2 + i % 2) * 4];
        for (uint32_t c = 0; c < 3; ++c) sum[c] += uint32_t(p[c]) * p[3];
        alpha += p[3];
      }
      uint8_t* q = &out[(size_t(y) * half + x) * 4];
      for (uint32_t c = 0; c < 3; ++c) q[c] = alpha ? uint8_t((sum[c] + alpha / 2) / alpha) : 0;
      q[3] = uint8_t((alpha + 2) / 4);
    }
  return out;
}

void EncodeAlpha(const Texels& texels, uint8_t* out) {
  uint8_t low = 255, high = 0;
  for (const auto& t : texels) low = std::min(low, t[3]), high = std::max(high, t[3]);
  out[0] = high;
  out[1] = low;
  uint64_t bits = 0;
  if (high > low) {
    uint32_t palette[8] = {high, low};
    for (uint32_t i = 1; i < 7; ++i) palette[i + 1] = ((7 - i) * high + i * low + 3) / 7;
    for (uint32_t i = 0; i < 16; ++i) {
      uint32_t best = 0, best_error = 256;
      for (uint32_t k = 0; k < 8; ++k) {
        const uint32_t error = uint32_t(std::abs(int(palette[k]) - int(texels[i][3])));
        if (error < best_error) best = k, best_error = error;
      }
      bits |= uint64_t(best) << (i * 3);
    }
  }
  for (uint32_t i = 0; i < 6; ++i) out[2 + i] = uint8_t(bits >> (i * 8));
}

uint16_t Pack565(const uint8_t* c) {
  return uint16_t(((c[0] * 31 + 127) / 255) << 11 | ((c[1] * 63 + 127) / 255) << 5 | ((c[2] * 31 + 127) / 255));
}

void Unpack565(uint16_t v, int* c) {
  const int r = v >> 11, g = (v >> 5) & 63, b = v & 31;
  c[0] = (r << 3) | (r >> 2);
  c[1] = (g << 2) | (g >> 4);
  c[2] = (b << 3) | (b >> 2);
}

void EncodeColor(const Texels& texels, uint8_t* out) {
  uint8_t low[3] = {255, 255, 255}, high[3] = {0, 0, 0};
  bool visible = false;
  for (const auto& t : texels) {
    if (!t[3]) continue;
    visible = true;
    for (uint32_t c = 0; c < 3; ++c) low[c] = std::min(low[c], t[c]), high[c] = std::max(high[c], t[c]);
  }
  if (!visible) std::memset(low, 0, 3), std::memset(high, 0, 3);
  uint16_t first = Pack565(high), second = Pack565(low);
  if (first < second) std::swap(first, second);
  int palette[4][3];
  Unpack565(first, palette[0]);
  Unpack565(second, palette[1]);
  for (uint32_t c = 0; c < 3; ++c) {
    palette[2][c] = (2 * palette[0][c] + palette[1][c]) / 3;
    palette[3][c] = (palette[0][c] + 2 * palette[1][c]) / 3;
  }
  uint32_t bits = 0;
  for (uint32_t i = 0; first != second && i < 16; ++i) {
    uint32_t best = 0;
    int best_error = INT32_MAX;
    for (uint32_t k = 0; k < 4; ++k) {
      int error = 0;
      for (uint32_t c = 0; c < 3; ++c) {
        const int d = palette[k][c] - int(texels[i][c]);
        error += d * d;
      }
      if (error < best_error) best = k, best_error = error;
    }
    bits |= best << (i * 2);
  }
  out[0] = uint8_t(first);
  out[1] = uint8_t(first >> 8);
  out[2] = uint8_t(second);
  out[3] = uint8_t(second >> 8);
  for (uint32_t i = 0; i < 4; ++i) out[4 + i] = uint8_t(bits >> (i * 8));
}

std::vector<uint8_t> EncodeLevel(const std::vector<uint8_t>& rgba, uint32_t size) {
  const uint32_t blocks = (size + 3) / 4;
  std::vector<uint8_t> out(size_t(blocks) * blocks * kBlockBytes);
  for (uint32_t by = 0; by < blocks; ++by)
    for (uint32_t bx = 0; bx < blocks; ++bx) {
      Texels texels;
      for (uint32_t i = 0; i < 16; ++i) {
        const uint32_t x = std::min(bx * 4 + i % 4, size - 1), y = std::min(by * 4 + i / 4, size - 1);
        std::memcpy(texels[i].data(), &rgba[(size_t(y) * size + x) * 4], 4);
      }
      uint8_t* block = &out[(size_t(by) * blocks + bx) * kBlockBytes];
      EncodeAlpha(texels, block);
      EncodeColor(texels, block + 8);
    }
  return out;
}

const std::vector<std::vector<uint8_t>>& SwitchController() {
  static std::vector<std::vector<uint8_t>> levels;
  static std::once_flag once;
  std::call_once(once, [] {
    int width = 0, height = 0;
    std::vector<uint8_t> rgba =
        ButtonsByPosition()
            ? rex::ui::DecodeImageRGBA(kSwitchControllerXboxPng, sizeof(kSwitchControllerXboxPng), width, height)
            : rex::ui::DecodeImageRGBA(kSwitchControllerPng, sizeof(kSwitchControllerPng), width, height);
    if (rgba.empty() || uint32_t(width) != kSize || uint32_t(height) != kSize) {
      REXLOG_WARN("[buttons] the Switch controller picture does not decode to {}x{}", kSize, kSize);
      return;
    }
    for (uint32_t size = kSize;; size /= 2) {
      levels.push_back(EncodeLevel(rgba, size));
      if (size == 1) break;
      rgba = HalveImage(rgba, size);
    }
  });
  return levels;
}

uint64_t Hash(const PictureLevel* levels, uint32_t count) {
  std::vector<uint8_t> data;
  for (uint32_t i = 0; i < count && LevelSize(i) >= 4; ++i) {
    const PictureLevel& level = levels[i];
    if (!level.blocks) continue;
    for (uint32_t y = 0; y < level.blocks_h; ++y) {
      const uint8_t* row = level.blocks + size_t(y) * level.row_pitch;
      data.insert(data.end(), row, row + size_t(level.blocks_w) * kBlockBytes);
    }
  }
  return XXH3_64bits(data.data(), data.size());
}

}  // namespace

bool SwitchControllerCandidate(uint32_t width, uint32_t height) {
  return width == kSize && height == kSize && REXCVAR_GET(gtav_switch_buttons);
}

void DrawSwitchController(const PictureLevel* levels, uint32_t count) {
  if (Hash(levels, count) != kXboxControllerTexture) return;
  REXLOG_INFO("[buttons] the controls screen shows a Switch controller");
  const auto& picture = SwitchController();
  for (uint32_t i = 0; i < count && i < picture.size(); ++i) {
    const PictureLevel& level = levels[i];
    if (!level.blocks || level.blocks_w != LevelBlocks(i) || level.blocks_h != LevelBlocks(i)) continue;
    const size_t row_bytes = size_t(level.blocks_w) * kBlockBytes;
    for (uint32_t y = 0; y < level.blocks_h; ++y)
      std::memcpy(level.blocks + size_t(y) * level.row_pitch, picture[i].data() + y * row_bytes, row_bytes);
  }
}

}  // namespace gtav::menu
