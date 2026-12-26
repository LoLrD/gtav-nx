#include "gtav_hud_scale.h"


#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/platform.h>
#include <rex/ppc.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <mutex>

#if REX_PLATFORM_SWITCH
#include <rex/ui/switch_saltynx.h>
#include <switch.h>
#endif

REX_EXTERN(sub_822A57B8);
REX_EXTERN(sub_82280D90);
REX_EXTERN(sub_83703560);

REXCVAR_DEFINE_DOUBLE(gtav_radar_scale, 1.0, "GTAV",
                      "HUD size (1.0 = normal, 1.25 = large, 1.5 = extra large). Scales the radar, feed, "
                      "help text, wanted stars, ammo, cash, street/vehicle names, phone, character wheel, "
                      "button prompts and shop menus. Normal when docked.")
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
constexpr uint32_t kGameStreamPos = 0x839F7EF0;
constexpr std::array<uint32_t, 3> kScaledMiniMapIndices = {0, 6, 7};

constexpr uint32_t kHudArray = 0x839F9820;
constexpr uint32_t kHudStride = 120;
constexpr uint32_t kPhonePosition = 0x838D8810;
constexpr uint32_t kPhoneRotation = 0x838D8800;
constexpr int32_t kMovieLimit = 50;
constexpr uint32_t kMovieNameOffset = 136;
constexpr size_t kMovieNameSize = 64;

constexpr double kBaseSubtitleFontSize = 20.0;
constexpr uint32_t kSubtitleBufSize = 4096;

struct MiniMapRect {
  float pos_x = 0.0f;
  float pos_y = 0.0f;
  float size_x = 0.0f;
  float size_y = 0.0f;

  bool operator==(const MiniMapRect&) const = default;
};

struct HudComponent {
  uint32_t id;
  float size_x = 0.0f;
  float size_y = 0.0f;
  bool ready = false;
};

std::mutex g_hud_mutex;
std::array<HudComponent, 11> g_components = {
    {{1}, {2}, {3}, {6}, {7}, {8}, {9}, {10}, {11}, {12}, {13}}};
// Protected by g_hud_mutex. Zero forces the first update, including a docked start.
float g_last_hud_scale = 0.0f;
bool g_refresh_components = false;

bool g_minimap_ready = false;
std::array<MiniMapRect, kScaledMiniMapIndices.size()> g_orig_minimap{};
std::array<MiniMapRect, kScaledMiniMapIndices.size()> g_applied_minimap{};
bool g_feed_ready = false;
float g_orig_feed_pos_x = 0.0f;
float g_orig_feed_pos_y = 0.0f;
float g_orig_feed_size_x = 0.0f;
float g_orig_feed_size_y = 0.0f;

std::mutex g_subtitle_mutex;
uint32_t g_subtitle_guest_buf = 0;
uint32_t g_gfx_scratch_buf = 0;
float g_applied_clip_scale = 0.0f;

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

void StoreBeDouble(uint8_t* p, double v) {
  uint64_t bits = 0;
  std::memcpy(&bits, &v, sizeof(bits));
  StoreBe32(p + 0, uint32_t(bits >> 32));
  StoreBe32(p + 4, uint32_t(bits));
}

bool ConsoleDocked() {
#if REX_PLATFORM_SWITCH
  return rex::ui::switch_saltynx::BaseMode(appletGetOperationMode() == AppletOperationMode_Console);
#else
  return false;
#endif
}

float HudScale() {
  if (ConsoleDocked()) return 1.0f;
  const double scale = REXCVAR_GET(gtav_radar_scale);
  return std::isfinite(scale) ? float(std::clamp(scale, 1.0, 1.5)) : 1.0f;
}

float HudScaleT(float scale) { return (scale - 1.0f) / 0.5f; }
float HelpTextScale() { return 1.0f + 0.30f * HudScaleT(HudScale()); }
float PhoneScale() { return 1.0f + 0.25f * HudScaleT(HudScale()); }
float PlayerSwitchScale() { return 1.0f + 0.25f * HudScaleT(HudScale()); }

void ApplyRadarScaleLocked(uint8_t* base, float scale) {
  if (!g_minimap_ready) return;
  const float extra = scale - 1.0f;
  const float t = HudScaleT(scale);
  const float edge_shift_x = -0.032f * t;
  const float edge_shift_y = +0.028f * t;
  for (size_t i = 0; i < kScaledMiniMapIndices.size(); ++i) {
    uint8_t* entry = base + kMiniMapArray + kScaledMiniMapIndices[i] * kMiniMapStride + kMiniMapPosXOffset;
    const MiniMapRect& orig = g_orig_minimap[i];
    const bool is_mask = (i != 0);
    const bool pad = is_mask && extra > 0.01f;
    const float mask_pad_x = pad ? 0.0014f : 0.0f;
    const float mask_pad_y = pad ? 0.0025f : 0.0f;
    auto& applied = g_applied_minimap[i];
    applied = {orig.pos_x * scale + edge_shift_x - mask_pad_x, orig.pos_y * scale + edge_shift_y,
               orig.size_x * scale + 2.0f * mask_pad_x, orig.size_y * scale + mask_pad_y};
    StoreBeFloat(entry + 0, applied.pos_x);
    StoreBeFloat(entry + 4, applied.pos_y);
    StoreBeFloat(entry + 8, applied.size_x);
    StoreBeFloat(entry + 12, applied.size_y);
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

// Commit a change only together with the radar write and a pending guest refresh.
// The parser and settings callbacks can run before or between HUD frames.
void UpdateHudScaleLocked(uint8_t* base, float scale, bool force_radar = false) {
  const bool changed = scale != g_last_hud_scale;
  if (changed || force_radar) ApplyRadarScaleLocked(base, scale);
  if (changed) {
    g_last_hud_scale = scale;
    g_refresh_components = true;
  }
}

void SnapshotAndApplyMiniMap(uint8_t* base) {
  const float scale = HudScale();
  std::lock_guard lock(g_hud_mutex);
  for (size_t i = 0; i < kScaledMiniMapIndices.size(); ++i) {
    const uint8_t* entry = base + kMiniMapArray + kScaledMiniMapIndices[i] * kMiniMapStride + kMiniMapPosXOffset;
    const MiniMapRect current = {
        LoadBeFloat(entry + 0),
        LoadBeFloat(entry + 4),
        LoadBeFloat(entry + 8),
        LoadBeFloat(entry + 12),
    };
    // A repeated parser pass can leave our previous scaled rectangle in place.
    if (!g_minimap_ready || current != g_applied_minimap[i]) g_orig_minimap[i] = current;
  }
  g_minimap_ready = true;
  UpdateHudScaleLocked(base, scale, true);
}

void ApplyComponentSizesLocked(uint8_t* base, float hud_scale, bool capture) {
  const float upper_right = 1.0f + 0.25f * HudScaleT(hud_scale);
  const float help = 1.0f + 0.30f * HudScaleT(hud_scale);
  for (auto& component : g_components) {
    uint8_t* entry = base + kHudArray + component.id * kHudStride;
    if (!entry[24]) continue;
    // The parser can skip an already initialized entry. Never use our scaled size as the new baseline.
    if (!component.ready) {
      if (!capture) continue;
      const float x = LoadBeFloat(entry + 76);
      const float y = LoadBeFloat(entry + 80);
      if (!std::isfinite(x) || !std::isfinite(y)) continue;
      component.size_x = x;
      component.size_y = y;
      component.ready = true;
    }
    const float scale = (component.id >= 10 && component.id <= 12) ? help : upper_right;
    StoreBeFloat(entry + 76, component.size_x * scale);
    StoreBeFloat(entry + 80, component.size_y * scale);
  }
}

void SnapshotAndApplyComponents(uint8_t* base) {
  const float scale = HudScale();
  std::lock_guard lock(g_hud_mutex);
  UpdateHudScaleLocked(base, scale);
  ApplyComponentSizesLocked(base, scale, true);
}

void RefreshComponents(PPCContext& ctx, uint8_t* base) {
  const float scale = HudScale();
  decltype(g_components) components;
  {
    std::lock_guard lock(g_hud_mutex);
    // The feed can be initialized later than the minimap.
    const bool feed_ready = g_minimap_ready && !g_feed_ready && LoadBeFloat(base + kGameStreamPos + 8) > 0.05f;
    UpdateHudScaleLocked(base, scale, feed_ready);
    if (!g_refresh_components) return;
    g_refresh_components = false;
    ApplyComponentSizesLocked(base, scale, false);
    components = g_components;
  }
  // Guest calls can re-enter HUD hooks. Never hold g_hud_mutex across them.
  const int32_t hud_movie_index = int32_t(Be32(base + kHudArray + 8));
  if (hud_movie_index < 0 || hud_movie_index >= kMovieLimit) return;
  for (const auto& component : components) {
    if (!component.ready) continue;
    const uint8_t* entry = base + kHudArray + component.id * kHudStride;
    if (!entry[24]) continue;
    // SET_COMPONENT_POSITION clears both override coordinates, even if the movie call fails.
    const float override_x = LoadBeFloat(entry + 100);
    const float override_y = LoadBeFloat(entry + 104);
    if (!std::isfinite(override_x) || !std::isfinite(override_y) || override_x > -900.0f || override_y > -900.0f)
      continue;
    const PPCContext saved = ctx;
    ctx.r3.u64 = component.id;
    sub_822A57B8(ctx, base);
    ctx = saved;
  }
}

void HandleScaleformMovie(PPCContext& ctx, const uint8_t* base) {
  constexpr uint32_t kHandles = 0x83B53200;
  constexpr uint32_t kMovies = 0x839F7F10;
  constexpr uint32_t kMovieStride = 432;
  constexpr char kPlayerSwitch[] = "PLAYER_SWITCH";
  constexpr char kPlayerSwitchStats[] = "PLAYER_SWITCH_STATS_PANEL";
  constexpr char kInstructionalButtons[] = "instructional_buttons";
  static_assert(kMovieNameOffset + kMovieNameSize <= kMovieStride &&
                sizeof(kPlayerSwitch) <= kMovieNameSize &&
                sizeof(kPlayerSwitchStats) <= kMovieNameSize &&
                sizeof(kInstructionalButtons) <= kMovieNameSize);
  const uint32_t handle = ctx.r3.u32;
  if (handle == 0 || handle > 10) return;
  const uint8_t* slot = base + kHandles + (handle - 1) * 64;
  if (!slot[4] || slot[5]) return;
  const uint32_t index = Be32(slot);
  const uint32_t count = (uint32_t(base[kMovies + 4]) << 8) | base[kMovies + 5];
  if (index >= count || count > kMovieLimit) return;

  const uint32_t movies = Be32(base + kMovies);
  if (movies < 0x10000 || (movies & 3) || uint64_t(movies) + count * kMovieStride > (1ull << 32)) return;
  auto* kernel = REX_KERNEL_STATE();
  auto* memory = kernel ? kernel->memory() : nullptr;
  const uint32_t address = movies + index * kMovieStride;
  auto* heap = memory ? memory->LookupHeap(address) : nullptr;
  if (!heap || heap->QueryRangeAccess(address, address + (kMovieStride - 1)) == rex::memory::PageAccess::kNoAccess)
    return;
  const uint8_t* movie = memory->TranslateVirtual(address);
  if (!movie || Be32(movie + 392) != 3) return;

  const char* name = reinterpret_cast<const char*>(movie + kMovieNameOffset);
  const bool is_wheel = std::memcmp(name, kPlayerSwitch, sizeof(kPlayerSwitch)) == 0;
  const bool is_stats = std::memcmp(name, kPlayerSwitchStats, sizeof(kPlayerSwitchStats)) == 0;
  const bool is_buttons = std::memcmp(name, kInstructionalButtons, sizeof(kInstructionalButtons)) == 0;
  if (!is_wheel && !is_stats && !is_buttons) return;

  const double scale = PlayerSwitchScale();
  if (scale == 1.0) return;
  const double width = ctx.f3.f64;
  const double height = ctx.f4.f64;
  ctx.f3.f64 = width * scale;
  ctx.f4.f64 = height * scale;
  if (is_buttons) {
    // Full-screen stage anchored at bottom-right safezone (0.95, 0.95).
    ctx.f1.f64 = 0.95 - (0.95 - ctx.f1.f64) * scale;
    ctx.f2.f64 = 0.95 - (0.95 - ctx.f2.f64) * scale;
    return;
  }
  // Preserve cx - w/2 and cy - h/2 in bottom-right aligned coordinates, including any inset.
  ctx.f1.f64 += (ctx.f3.f64 - width) * 0.5;
  if (is_stats) {
    // Stats panel grows upward above the wheel (+Y is down in sub_82C9DD58).
    // Match the wheel's upward growth (h=0.175) plus a proportional gap.
    ctx.f2.f64 -= (ctx.f4.f64 - height) * 0.5 + 0.18 * (scale - 1.0);
  } else {
    ctx.f2.f64 += (ctx.f4.f64 - height) * 0.5;
  }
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

bool SetMovieVarDouble(PPCContext& ctx, uint8_t* base, uint32_t movie_view, const char* path, double val) {
  if (!movie_view || !path || !path[0]) return false;
  if (!g_gfx_scratch_buf) {
    g_gfx_scratch_buf = REX_KERNEL_MEMORY()->SystemHeapAlloc(256);
    if (!g_gfx_scratch_buf) return false;
  }
  const size_t len = std::strlen(path);
  if (len >= 236) return false;
  uint8_t* val_ptr = base + g_gfx_scratch_buf;
  StoreBe32(val_ptr + 0, 0);
  StoreBe32(val_ptr + 4, 3);  // GFxValue::VT_Number
  StoreBeDouble(val_ptr + 8, val);
  std::memcpy(base + g_gfx_scratch_buf + 16, path, len + 1);

  const PPCContext saved = ctx;
  ctx.r3.u64 = movie_view;
  ctx.r4.u64 = g_gfx_scratch_buf + 16;
  ctx.r5.u64 = g_gfx_scratch_buf;
  ctx.r6.u64 = 0;
  sub_83703560(ctx, base);
  const bool ok = (ctx.r3.u32 & 0xFFu) != 0;
  ctx = saved;
  return ok;
}

uint32_t GetMovieView(PPCContext& ctx, uint8_t* base, int32_t movie_index) {
  if (movie_index < 0 || movie_index >= kMovieLimit) return 0;
  const PPCContext saved = ctx;
  ctx.r3.u64 = uint32_t(movie_index);
  sub_82280D90(ctx, base);
  const uint32_t view = ctx.r3.u32;
  ctx = saved;
  return view;
}

void UpdateHudMovieScales(PPCContext& ctx, uint8_t* base) {
  const float hud_scale = HudScale();
  if (hud_scale == 1.0f && g_applied_clip_scale == 1.0f) return;
  const int32_t hud_idx = int32_t(Be32(base + kHudArray + 8));
  if (hud_idx < 0 || hud_idx >= kMovieLimit) return;

  const uint32_t hud_view = GetMovieView(ctx, base, hud_idx);
  if (!hud_view) return;

  const double pct_upper = 100.0 * (1.0 + 0.25 * HudScaleT(hud_scale));
  const double pct_help = 100.0 * HelpTextScale();

  static const struct {
    uint32_t id;
    bool is_help;
  } kCompTargets[] = {
      {1, false},   // HUD_WANTED_STARS
      {2, false},   // HUD_WEAPON_ICON
      {3, false},   // HUD_CASH
      {6, false},   // HUD_VEHICLE_NAME
      {7, false},   // HUD_AREA_NAME
      {8, false},   // HUD_VEHICLE_CLASS
      {9, false},   // HUD_STREET_NAME
      {10, true},   // HUD_HELP_TEXT
      {11, true},   // HUD_FLOATING_HELP_TEXT_1
      {12, true},   // HUD_FLOATING_HELP_TEXT_2
      {13, false},  // HUD_CASH_CHANGE
  };

  bool any_ok = false;
  for (const auto& t : kCompTargets) {
    const double pct = t.is_help ? pct_help : pct_upper;
    char path_x[80], path_y[80];
    std::snprintf(path_x, sizeof(path_x), "HUD.COMPONENT_ARRAY.%u._mc._xscale", t.id);
    std::snprintf(path_y, sizeof(path_y), "HUD.COMPONENT_ARRAY.%u._mc._yscale", t.id);
    if (SetMovieVarDouble(ctx, base, hud_view, path_x, pct) &&
        SetMovieVarDouble(ctx, base, hud_view, path_y, pct)) {
      any_ok = true;
    }
  }

  if (any_ok) g_applied_clip_scale = hud_scale;
}

}  // namespace

void ApplyHudScale(uint8_t* base) {
  const float scale = HudScale();
  std::lock_guard lock(g_hud_mutex);
  UpdateHudScaleLocked(base, scale, true);
}

// Older menu builds still call this entry point.
void ApplyRadarScale(uint8_t* base) { ApplyHudScale(base); }

}  // namespace gtav::hud

REX_EXTERN(__imp__sub_8224A3B0);
REX_HOOK_RAW(sub_8224A3B0) {
  __imp__sub_8224A3B0(ctx, base);
  gtav::hud::SnapshotAndApplyMiniMap(base);
}

REX_EXTERN(__imp__sub_82268C78);
REX_HOOK_RAW(sub_82268C78) {
  const uint32_t range = ctx.r3.u32;
  __imp__sub_82268C78(ctx, base);
  if (range == (21u << 16)) gtav::hud::SnapshotAndApplyComponents(base);
}

REX_EXTERN(__imp__sub_822D38C8);
REX_HOOK_RAW(sub_822D38C8) {
  gtav::hud::RefreshComponents(ctx, base);
  __imp__sub_822D38C8(ctx, base);
}

REX_EXTERN(__imp__sub_826C1B70);
REX_HOOK_RAW(sub_826C1B70) {
  if (ctx.r5.u32 == gtav::hud::kPhonePosition && ctx.r7.u32 == gtav::hud::kPhoneRotation) {
    ctx.f1.f64 *= gtav::hud::PhoneScale();
  }
  __imp__sub_826C1B70(ctx, base);
}

REX_EXTERN(__imp__sub_826EA150);
REX_HOOK_RAW(sub_826EA150) {
  ctx.f1.f64 *= gtav::hud::PhoneScale();
  __imp__sub_826EA150(ctx, base);
}

REX_EXTERN(__imp__sub_82C9DD58);
REX_HOOK_RAW(sub_82C9DD58) {
  gtav::hud::HandleScaleformMovie(ctx, base);
  __imp__sub_82C9DD58(ctx, base);
}

REX_EXTERN(__imp__sub_822B6C50);
REX_HOOK_RAW(sub_822B6C50) {
  const double scale = REXCVAR_GET(gtav_subtitle_scale);
  if (scale > 1.01 && ctx.r3.u32) {
    ctx.r3.u64 = gtav::hud::WrapSubtitleText(base, ctx.r3.u32, scale);
  }
  __imp__sub_822B6C50(ctx, base);
}

REX_EXTERN(__imp__sub_8227FF48);
REX_HOOK_RAW(sub_8227FF48) {
  __imp__sub_8227FF48(ctx, base);
  gtav::hud::UpdateHudMovieScales(ctx, base);
}
