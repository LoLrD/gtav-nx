#pragma once

#include <cstdint>

namespace renut::gpu {

enum class HudBlend : uint8_t { kNothing, kHeld, kUnknown };

constexpr uint32_t kXenosBlendZero = 0, kXenosBlendOne = 1, kXenosBlendInvSrcAlpha = 7;

constexpr bool ReadsTarget(uint32_t factor) { return (factor >= 8 && factor <= 11) || factor == 16; }

constexpr HudBlend HudBlendOf(uint32_t blend_control, uint32_t color_mask) {
  const uint32_t rgb = color_mask & 7u;
  if (!rgb) return HudBlend::kNothing;
  const uint32_t source = blend_control & 31u, op = (blend_control >> 5) & 7u, kept = (blend_control >> 8) & 31u;
  const bool held = rgb == 7u && op == 0 && !ReadsTarget(source) &&
                    (kept == kXenosBlendOne || kept == kXenosBlendInvSrcAlpha);
  return held ? HudBlend::kHeld : HudBlend::kUnknown;
}

constexpr uint32_t HudLayerBlendControl(uint32_t blend_control) {
  const bool adds = ((blend_control >> 8) & 31u) == kXenosBlendOne;
  const uint32_t source = adds ? kXenosBlendZero : kXenosBlendOne, kept = adds ? kXenosBlendOne : kXenosBlendInvSrcAlpha;
  return (blend_control & 0xFFFFu) | source << 16 | kept << 24;
}

}  // namespace renut::gpu
