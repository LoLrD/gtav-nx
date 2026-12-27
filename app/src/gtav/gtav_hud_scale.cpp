#include "gtav_hud_scale.h"

#include "gtav_script_vm.h"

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
#include <iterator>
#include <mutex>

REX_EXTERN(sub_822A57B8);
REX_EXTERN(sub_82280D90);
REX_EXTERN(sub_83703560);
REX_EXTERN(__imp__sub_82C812B8);

REXCVAR_DEFINE_DOUBLE(gtav_radar_scale, 1.0, "GTAV",
                      "HUD size (1.0 = normal, 1.25 = large, 1.5 = extra large): the radar, the feed, the help text, "
                      "the wanted stars, ammo and cash, the street and vehicle names, the phone, the character wheel, the "
                      "button prompts and the menus of the shops. On the TV only the radar and the feed. Applied "
                      "immediately.")
    .range(1.0, 1.5);

REXCVAR_DEFINE_DOUBLE(gtav_subtitle_scale, 1.0, "GTAV",
                      "Scale factor for in-game subtitles (1.0 = normal, 1.3 = large, 1.6 = extra large). Applied "
                      "immediately.")
    .range(1.0, 2.0);

namespace banjo::renut_gpu {
bool ConsoleModeDocked();
}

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
constexpr uint32_t kGfxNumber = 3;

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
float g_last_radar_scale = 0.0f;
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
float g_applied_clip_scale = 1.0f;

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

float RadarScale() {
  const double scale = REXCVAR_GET(gtav_radar_scale);
  return std::isfinite(scale) ? float(std::clamp(scale, 1.0, 1.5)) : 1.0f;
}

float HudScale() { return banjo::renut_gpu::ConsoleModeDocked() ? 1.0f : RadarScale(); }

float HudScaleT(float scale) { return (scale - 1.0f) / 0.5f; }
float HelpTextScale() { return 1.0f + 0.30f * HudScaleT(HudScale()); }
float PhoneScale() { return 1.0f + 0.25f * HudScaleT(HudScale()); }
float PlayerSwitchScale() { return 1.0f + 0.25f * HudScaleT(HudScale()); }
float ShopMenuScale() { return 1.0f + 0.25f * HudScaleT(HudScale()); }

enum class ShopDraw : uint8_t { kSprite, kRect, kEndText, kTextScale, kTextWrap };

constexpr std::array<uint32_t, 5> kShopDrawArguments = {11, 8, 2, 2, 2};

struct ShopProfile {
  uint32_t hash;
  uint32_t code_length;
  uint32_t menu_start;
  uint32_t menu_end;
  uint32_t draw_rect_pc;
  uint32_t end_text_pcs[3];
  uint32_t set_text6_pcs[3];
  uint32_t set_text6_callers[4];
  uint32_t set_text1_pcs[2];
  uint32_t set_text1_callers[2];
  uint32_t set_text0_pcs[2];
  uint32_t set_text0_callers[3];
  uint32_t stat_end_text_start;
  uint32_t stat_end_text_end;
  uint32_t stat_set_text6_start;
  uint32_t stat_set_text6_end;
  uint32_t stat_rect_callers[3];
  uint32_t intro_start;
  uint32_t intro_end;
  uint32_t intro_end_text;
};

constexpr ShopProfile kShopProfiles[] = {
    {
        0xF8A3166Bu, 0xA77E5u,
        0x3B61Eu, 0x3DDB2u, 0x3E929u,
        {0x3DE44u, 0x3DE60u, 0x3E858u},
        {0x3DFFFu, 0x3E013u, 0x3E026u},
        {0x3C618u, 0x3CDDFu, 0x3D694u, 0x3D8FAu},
        {0x3E7FBu, 0x3E81Fu},
        {0x3BDB7u, 0x3C228u},
        {0x3E8BEu, 0x3E8E4u},
        {0x3B7ACu, 0x3B909u, 0x3E883u},
        0u, 0u, 0u, 0u, {0u, 0u, 0u},
        0x89716u, 0x898F4u, 0x8984Du,
    },
    {
        0x1DC6B680u, 0xB048Fu,
        0x5CF1Eu, 0x5F6B1u, 0x5CE2Eu,
        {0x5F743u, 0x5F75Fu, 0x5FD36u},
        {0x5CB38u, 0x5CB4Cu, 0x5CB5Fu},
        {0x5DF17u, 0x5E6DEu, 0x5EF93u, 0x5F1F9u},
        {0x5FCD9u, 0x5FCFDu},
        {0x5D6B7u, 0x5DB27u},
        {0x5FD9Cu, 0x5FDC2u},
        {0x5D0ACu, 0x5D209u, 0x5FD61u},
        0x5C159u, 0x5C1CEu, 0x5C146u, 0x5C1BBu,
        {0x5C118u, 0x5C992u, 0x5C9B0u},
        0x93ABFu, 0x93C9Du, 0x93BF6u,
    },
    {
        0x1BEB0BF6u, 0x6423Eu,
        0x12069u, 0x147FCu, 0x11F79u,
        {0x1488Eu, 0x148AAu, 0x14E80u},
        {0x11C83u, 0x11C97u, 0x11CAAu},
        {0x13060u, 0x13827u, 0x140DEu, 0x14344u},
        {0x14E23u, 0x14E47u},
        {0x12802u, 0x12C71u},
        {0x14EE6u, 0x14F0Cu},
        {0x121F7u, 0x12354u, 0x14EABu},
        0x11442u, 0x114B7u, 0x1142Fu, 0x114A4u,
        {0x11401u, 0x11ADDu, 0x11AFBu},
        0x5CF07u, 0x5D0E5u, 0x5D03Eu,
    },
    {
        0xB7895F57u, 0x60275u,
        0x22452u, 0x24BE6u, 0x2575Cu,
        {0x24C78u, 0x24C94u, 0x2568Bu},
        {0x24E33u, 0x24E47u, 0x24E5Au},
        {0x23449u, 0x23C10u, 0x244C8u, 0x2472Eu},
        {0x2562Eu, 0x25652u},
        {0x22BEBu, 0x2305Au},
        {0x256F1u, 0x25717u},
        {0x225E0u, 0x2273Du, 0x256B6u},
        0u, 0u, 0u, 0u, {0u, 0u, 0u},
        0x44EDDu, 0x450BBu, 0x45014u,
    },
    {
        0xC0D26565u, 0x65BD7u,
        0x317D5u, 0x33F68u, 0x34AE1u,
        {0x33FFAu, 0x34018u, 0x34A10u},
        {0x341B7u, 0x341CBu, 0x341DEu},
        {0x327CEu, 0x32F95u, 0x3384Au, 0x33AB0u},
        {0x349B3u, 0x349D7u},
        {0x31F6Eu, 0x323DEu},
        {0x34A76u, 0x34A9Cu},
        {0x31963u, 0x31AC0u, 0x34A3Bu},
        0u, 0u, 0u, 0u, {0u, 0u, 0u},
        0x62A76u, 0x62C57u, 0x62BAFu,
    },
    {
        0x80925960u, 0x78B0Eu,
        0x33EA3u, 0x36638u, 0x3723Bu,
        {0x366CAu, 0x366E6u, 0x3716Au},
        {0x36885u, 0x36899u, 0x368ACu},
        {0x34E9Eu, 0x35665u, 0x35F1Au, 0x36180u},
        {0x3710Du, 0x37131u},
        {0x3463Eu, 0x34AAEu},
        {0x371D0u, 0x371F6u},
        {0x34033u, 0x34190u, 0x37195u},
        0u, 0u, 0u, 0u, {0u, 0u, 0u},
        0u, 0u, 0u,
    },
};

std::array<std::atomic<bool>, std::size(kShopProfiles)> g_shop_known{};

const ShopProfile* FindShopProfile(uint32_t hash) {
  for (size_t i = 0; i < std::size(kShopProfiles); ++i)
    if (kShopProfiles[i].hash == hash && g_shop_known[i].load(std::memory_order_relaxed)) return &kShopProfiles[i];
  return nullptr;
}

enum class ShopDrawSpace : uint8_t {
  kNone = 0,
  kMenu,
  kStatPanel,
  kIntro,
};

ShopDrawSpace ClassifyShopDraw(const ShopProfile& p, ShopDraw draw, uint32_t pc, const uint8_t* fp,
                               const uint8_t* args) {
  const auto caller = [&](uint32_t params) {
    if (args - fp < 4 * (params + 2)) return 0u;
    return guest::Get(fp + 4 * params) - 4;
  };
  const auto in_menu = [&](uint32_t at) { return at >= p.menu_start && at <= p.menu_end; };
  const auto in_intro = [&](uint32_t at) { return p.intro_start && at >= p.intro_start && at <= p.intro_end; };
  switch (draw) {
    case ShopDraw::kSprite:
      if (in_menu(pc)) return ShopDrawSpace::kMenu;
      return in_intro(pc) ? ShopDrawSpace::kIntro : ShopDrawSpace::kNone;
    case ShopDraw::kRect: {
      if (pc != p.draw_rect_pc) return ShopDrawSpace::kNone;
      const uint32_t at = caller(8);
      if (in_menu(at)) return ShopDrawSpace::kMenu;
      if (in_intro(at)) return ShopDrawSpace::kIntro;
      for (uint32_t r : p.stat_rect_callers) {
        if (r && at == r) return ShopDrawSpace::kStatPanel;
      }
      return ShopDrawSpace::kNone;
    }
    case ShopDraw::kEndText:
      if (in_menu(pc) || pc == p.end_text_pcs[0] || pc == p.end_text_pcs[1] || pc == p.end_text_pcs[2]) {
        return ShopDrawSpace::kMenu;
      }
      if (p.intro_end_text && pc == p.intro_end_text) return ShopDrawSpace::kIntro;
      if (p.stat_end_text_start && pc >= p.stat_end_text_start && pc <= p.stat_end_text_end) {
        return ShopDrawSpace::kStatPanel;
      }
      return ShopDrawSpace::kNone;
    case ShopDraw::kTextScale:
    case ShopDraw::kTextWrap:
      if (in_intro(pc) && pc < p.intro_end_text) return ShopDrawSpace::kIntro;
      if (pc == p.set_text6_pcs[0] || pc == p.set_text6_pcs[1] || pc == p.set_text6_pcs[2]) {
        const uint32_t at = caller(6);
        for (uint32_t c : p.set_text6_callers) {
          if (at == c) return ShopDrawSpace::kMenu;
        }
        if (p.stat_set_text6_start && at >= p.stat_set_text6_start && at <= p.stat_set_text6_end) {
          return ShopDrawSpace::kStatPanel;
        }
        return ShopDrawSpace::kNone;
      }
      if (pc == p.set_text1_pcs[0] || pc == p.set_text1_pcs[1]) {
        const uint32_t at = caller(1);
        return (at == p.set_text1_callers[0] || at == p.set_text1_callers[1]) ? ShopDrawSpace::kMenu
                                                                               : ShopDrawSpace::kNone;
      }
      if (pc == p.set_text0_pcs[0] || pc == p.set_text0_pcs[1]) {
        const uint32_t at = caller(0);
        const bool ok = at == p.set_text0_callers[0] || at == p.set_text0_callers[1] ||
                        (at == p.set_text0_callers[2] && draw == ShopDraw::kTextWrap);
        return ok ? ShopDrawSpace::kMenu : ShopDrawSpace::kNone;
      }
      return ShopDrawSpace::kNone;
  }
  return ShopDrawSpace::kNone;
}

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

void UpdateHudScaleLocked(uint8_t* base, float hud_scale, bool force_radar = false) {
  const float radar_scale = RadarScale();
  if (force_radar || radar_scale != g_last_radar_scale) {
    g_last_radar_scale = radar_scale;
    ApplyRadarScaleLocked(base, radar_scale);
  }
  if (hud_scale != g_last_hud_scale) {
    g_last_hud_scale = hud_scale;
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
    const bool feed_ready = g_minimap_ready && !g_feed_ready && LoadBeFloat(base + kGameStreamPos + 8) > 0.05f;
    UpdateHudScaleLocked(base, scale, feed_ready);
    if (!g_refresh_components) return;
    g_refresh_components = false;
    ApplyComponentSizesLocked(base, scale, false);
    components = g_components;
  }
  const int32_t hud_movie_index = int32_t(Be32(base + kHudArray + 8));
  if (hud_movie_index < 0 || hud_movie_index >= kMovieLimit) return;
  for (const auto& component : components) {
    if (!component.ready) continue;
    const uint8_t* entry = base + kHudArray + component.id * kHudStride;
    if (!entry[24]) continue;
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
  const double scale = PlayerSwitchScale();
  if (scale == 1.0) return;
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

  const double width = ctx.f3.f64;
  const double height = ctx.f4.f64;
  ctx.f3.f64 = width * scale;
  ctx.f4.f64 = height * scale;
  if (is_buttons) {
    ctx.f1.f64 = 0.95 - (0.95 - ctx.f1.f64) * scale;
    ctx.f2.f64 = 0.95 - (0.95 - ctx.f2.f64) * scale;
    return;
  }
  ctx.f1.f64 += (ctx.f3.f64 - width) * 0.5;
  if (is_stats) {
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
  StoreBe32(val_ptr + 4, kGfxNumber);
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
      {1, false},
      {2, false},
      {3, false},
      {6, false},
      {7, false},
      {8, false},
      {9, false},
      {10, true},
      {11, true},
      {12, true},
      {13, false},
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

void ScaleShopDraw(PPCContext& ctx, uint8_t* base, ShopDraw draw) {
  constexpr uint32_t kThreadOfTls = 308, kContext = 4, kProgram = 4, kStack = 80;
  const float scale = ShopMenuScale();
  if (scale == 1.0f) return;
  const uint32_t thread = guest::Get(guest::Host(base, guest::Get(guest::Host(base, ctx.r13.u32)) + kThreadOfTls));
  if (!thread) return;
  const uint8_t* context = guest::Host(base, thread + kContext);
  const ShopProfile* shop = FindShopProfile(guest::Get(context + kProgram));
  if (!shop) return;
  const uint8_t* call = guest::Host(base, ctx.r3.u32);
  const uint32_t count = guest::Get(call + vm::kCallCount), at = guest::Get(call + vm::kCallArgs);
  const uint32_t stack = guest::Get(context + kStack), top = guest::Get(context + vm::kSp);
  const uint32_t frame = guest::Get(context + vm::kFp), pc = guest::Get(context + vm::kPc);
  if (count != kShopDrawArguments[size_t(draw)] || top < count || top > guest::Get(context + vm::kStackSize) ||
      frame > top - count || at != stack + 4 * (top - count))
    return;
  uint8_t* args = guest::Host(base, at);
  const ShopDrawSpace space = ClassifyShopDraw(*shop, draw, pc, guest::Host(base, stack + 4 * frame), args);
  if (space == ShopDrawSpace::kNone) return;

  const auto read = [&](uint32_t i) { return vm::AsFloat(guest::Get(args + 4 * i)); };
  const auto write = [&](uint32_t i, float value) { guest::Put(args + 4 * i, vm::AsBits(value)); };
  if (draw == ShopDraw::kTextScale) {
    if (read(0) != 0.0f) write(0, read(0) * scale);
    write(1, read(1) * scale);
    return;
  }
  if (draw == ShopDraw::kTextWrap && read(0) == 0.0f && read(1) == 1.0f) return;

  const uint32_t first = draw == ShopDraw::kSprite ? 2 : 0;
  const float x = read(first), y = read(first + 1);
  if (draw == ShopDraw::kEndText && pc == shop->end_text_pcs[2]) {
    write(0, 0.0f);
    write(1, 0.35f * scale);
    PPCContext font_ctx = ctx;
    __imp__sub_82C812B8(font_ctx, base);
  }
  if (space == ShopDrawSpace::kIntro) {
    write(first, x * scale);
    write(first + 1, y * scale);
  } else if (space == ShopDrawSpace::kStatPanel) {
    write(first, x * scale);
    if (draw == ShopDraw::kTextWrap) {
      write(first + 1, y * scale);
    } else {
      write(first + 1, y * scale + 0.90f * (scale - 1.0f));
    }
  } else {
    const auto position = [&](float v) { return 0.05f + (v - 0.05f) * scale; };
    write(first, position(x));
    write(first + 1, position(y));
  }
  if (draw == ShopDraw::kSprite || draw == ShopDraw::kRect) {
    write(first + 2, read(first + 2) * scale);
    write(first + 3, read(first + 3) * scale);
  }
}

}  // namespace

void NoteShopScript(const uint8_t* program) {
  constexpr uint32_t kCodeLength = 16, kHash = 56;
  const uint32_t hash = guest::Get(program + kHash), length = guest::Get(program + kCodeLength);
  for (size_t i = 0; i < std::size(kShopProfiles); ++i) {
    if (kShopProfiles[i].hash != hash) continue;
    const bool known = kShopProfiles[i].code_length == length;
    g_shop_known[i].store(known, std::memory_order_relaxed);
    if (!known) REXLOG_WARN("[hud] shop script {:08X} is not Title Update 27's: its menu keeps its size", hash);
  }
}

void ApplyHudScale(uint8_t* base) {
  const float scale = HudScale();
  std::lock_guard lock(g_hud_mutex);
  UpdateHudScaleLocked(base, scale, true);
}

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

REX_EXTERN(__imp__sub_82CB5758);
REX_HOOK_RAW(sub_82CB5758) {
  gtav::hud::ScaleShopDraw(ctx, base, gtav::hud::ShopDraw::kSprite);
  __imp__sub_82CB5758(ctx, base);
}

REX_EXTERN(__imp__sub_82CA0778);
REX_HOOK_RAW(sub_82CA0778) {
  gtav::hud::ScaleShopDraw(ctx, base, gtav::hud::ShopDraw::kRect);
  __imp__sub_82CA0778(ctx, base);
}

REX_EXTERN(__imp__sub_82C80688);
REX_HOOK_RAW(sub_82C80688) {
  gtav::hud::ScaleShopDraw(ctx, base, gtav::hud::ShopDraw::kEndText);
  __imp__sub_82C80688(ctx, base);
}

REX_HOOK_RAW(sub_82C812B8) {
  gtav::hud::ScaleShopDraw(ctx, base, gtav::hud::ShopDraw::kTextScale);
  __imp__sub_82C812B8(ctx, base);
}

REX_EXTERN(__imp__sub_82C81350);
REX_HOOK_RAW(sub_82C81350) {
  gtav::hud::ScaleShopDraw(ctx, base, gtav::hud::ShopDraw::kTextWrap);
  __imp__sub_82C81350(ctx, base);
}
