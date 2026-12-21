#include "gtav_hud_scale.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

REXCVAR_DEFINE_DOUBLE(gtav_radar_scale, 1.0, "GTAV",
                      "Scale factor for the minimap / radar (1.0 = original, 1.25 = 125%, 1.5 = 150%). Applied "
                      "immediately.")
    .range(1.0, 1.5);

REXCVAR_DEFINE_DOUBLE(gtav_subtitle_scale, 1.0, "GTAV",
                      "Scale factor for in-game subtitles (1.0 = normal, 1.3 = large, 1.6 = extra large). Applied "
                      "immediately.")
    .range(1.0, 2.0);

namespace gtav::hud {

namespace {

constexpr uint32_t kMiniMapArray = 0x839F8088;
constexpr uint32_t kMiniMapStride = 120;
constexpr uint32_t kMiniMapPosXOffset = 100;
constexpr uint32_t kGameStreamPos = 0x839F7EF0;  // frontend.xml <GameStream><position> (posX, posY, sizeX, sizeY)
constexpr std::array<uint32_t, 3> kScaledMiniMapIndices = {0, 6, 7};  // minimap, minimap_mask_16_9, minimap_mask_4_3

constexpr double kBaseSubtitleFontSize = 20.0;
constexpr uint32_t kSubtitleBufSize = 4096;

struct MiniMapRect {
  float pos_x = 0.0f;
  float pos_y = 0.0f;
  float size_x = 0.0f;
  float size_y = 0.0f;
};

std::mutex g_minimap_mutex;
bool g_minimap_ready = false;
std::array<MiniMapRect, kScaledMiniMapIndices.size()> g_orig_minimap{};
bool g_feed_ready = false;
float g_orig_feed_pos_x = 0.0f;
float g_orig_feed_pos_y = 0.0f;
float g_orig_feed_size_x = 0.0f;
float g_orig_feed_size_y = 0.0f;

std::mutex g_subtitle_mutex;
uint32_t g_subtitle_guest_buf = 0;

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void StoreBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24);
  p[1] = uint8_t(v >> 16);
  p[2] = uint8_t(v >> 8);
  p[3] = uint8_t(v);
}

float LoadBeFloat(const uint8_t* p) {
  const uint32_t bits = Be32(p);
  float v = 0.0f;
  std::memcpy(&v, &bits, sizeof(v));
  return v;
}

void StoreBeFloat(uint8_t* p, float v) {
  uint32_t bits = 0;
  std::memcpy(&bits, &v, sizeof(bits));
  StoreBe32(p, bits);
}

void ApplyRadarScaleLocked(uint8_t* base) {
  if (!g_minimap_ready) return;
  const float scale = float(std::clamp(REXCVAR_GET(gtav_radar_scale), 1.0, 1.5));
  const float extra = scale - 1.0f;
  const float t = std::clamp(extra / 0.5f, 0.0f, 1.0f);
  // Nudge scaled minimap toward the bottom-left corner to reclaim default safezone margin.
  const float edge_shift_x = -0.032f * t;
  const float edge_shift_y = +0.028f * t;
  for (size_t i = 0; i < kScaledMiniMapIndices.size(); ++i) {
    uint8_t* entry = base + kMiniMapArray + kScaledMiniMapIndices[i] * kMiniMapStride + kMiniMapPosXOffset;
    const MiniMapRect& orig = g_orig_minimap[i];
    const bool is_mask = (i != 0);
    // Tuck the scaled mask ~1.8 px behind the opaque 4-6 px left/right/top border of minimap.gfx
    // so fractional viewport rounding at any scale > 1.0 never exposes a 1 px sky gap.
    const bool pad = is_mask && extra > 0.01f;
    const float mask_pad_x = pad ? 0.0014f : 0.0f;
    const float mask_pad_y = pad ? 0.0025f : 0.0f;
    StoreBeFloat(entry + 0, orig.pos_x * scale + edge_shift_x - mask_pad_x);
    StoreBeFloat(entry + 4, orig.pos_y * scale + edge_shift_y);
    StoreBeFloat(entry + 8, orig.size_x * scale + 2.0f * mask_pad_x);
    StoreBeFloat(entry + 12, orig.size_y * scale + mask_pad_y);
  }
  uint8_t* feed = base + kGameStreamPos;
  if (!g_feed_ready && LoadBeFloat(feed + 8) > 0.05f) {
    g_orig_feed_pos_x = LoadBeFloat(feed + 0);
    g_orig_feed_pos_y = LoadBeFloat(feed + 4);
    g_orig_feed_size_x = LoadBeFloat(feed + 8);
    g_orig_feed_size_y = LoadBeFloat(feed + 12);
    g_feed_ready = true;
  }
  if (g_feed_ready) {
    const MiniMapRect& orig_map = g_orig_minimap[0];
    const float delta_pos_x = orig_map.pos_x * extra + edge_shift_x;
    const float delta_pos_y = orig_map.pos_y * extra + edge_shift_y;
    StoreBeFloat(feed + 0, g_orig_feed_pos_x + delta_pos_x);
    StoreBeFloat(feed + 4, g_orig_feed_pos_y + delta_pos_y);
    StoreBeFloat(feed + 8, g_orig_feed_size_x * scale);
    StoreBeFloat(feed + 12, g_orig_feed_size_y * scale);
  }
}

void SnapshotAndApplyMiniMap(uint8_t* base) {
  std::lock_guard lock(g_minimap_mutex);
  for (size_t i = 0; i < kScaledMiniMapIndices.size(); ++i) {
    const uint8_t* entry = base + kMiniMapArray + kScaledMiniMapIndices[i] * kMiniMapStride + kMiniMapPosXOffset;
    g_orig_minimap[i] = {
        LoadBeFloat(entry + 0),
        LoadBeFloat(entry + 4),
        LoadBeFloat(entry + 8),
        LoadBeFloat(entry + 12),
    };
  }
  g_minimap_ready = true;
  ApplyRadarScaleLocked(base);
  REXLOG_INFO("[hud] minimap snapshot captured (base size {:.4f}x{:.4f}), radar_scale={:.2f}",
              g_orig_minimap[0].size_x, g_orig_minimap[0].size_y, REXCVAR_GET(gtav_radar_scale));
}

uint32_t WrapSubtitleText(uint8_t* base, uint32_t guest_str, double scale) {
  if (!guest_str || scale <= 1.01) return guest_str;
  const char* src = reinterpret_cast<const char*>(base + guest_str);
  const size_t src_len = strnlen(src, kSubtitleBufSize - 64);
  if (src_len == 0) return guest_str;

  const int font_px = std::clamp(int(std::lround(kBaseSubtitleFontSize * scale)), 16, 72);
  std::lock_guard lock(g_subtitle_mutex);
  if (!g_subtitle_guest_buf) {
    g_subtitle_guest_buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(kSubtitleBufSize);
    if (!g_subtitle_guest_buf) return guest_str;
  }
  char* dst = reinterpret_cast<char*>(base + g_subtitle_guest_buf);
  const int n = std::snprintf(dst, kSubtitleBufSize, "<FONT SIZE='%d'>%.*s</FONT>", font_px, int(src_len), src);
  if (n <= 0 || size_t(n) >= kSubtitleBufSize) return guest_str;
  return g_subtitle_guest_buf;
}

}  // namespace

void ApplyRadarScale(uint8_t* base) {
  std::lock_guard lock(g_minimap_mutex);
  ApplyRadarScaleLocked(base);
}

}  // namespace gtav::hud

REX_EXTERN(__imp__sub_8224A3B0);
REX_HOOK_RAW(sub_8224A3B0) {
  __imp__sub_8224A3B0(ctx, base);
  gtav::hud::SnapshotAndApplyMiniMap(base);
}

REX_EXTERN(__imp__sub_822B6C50);
REX_HOOK_RAW(sub_822B6C50) {
  const double scale = REXCVAR_GET(gtav_subtitle_scale);
  if (scale > 1.01 && ctx.r3.u32) {
    ctx.r3.u64 = gtav::hud::WrapSubtitleText(base, ctx.r3.u32, scale);
  }
  __imp__sub_822B6C50(ctx, base);
}
