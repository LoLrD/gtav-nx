#include "gtav_ptx_cull.h"
#include "gtav_ptx_facing.h"

#include "renut_pch.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_ptx_screen_cull, true, "GTAV",
                    "Particles: a sprite that lies whole outside the screen's edges or behind the camera is left out "
                    "before its batch is sorted and its corners are computed; the others keep their corners");
REXCVAR_DEFINE_BOOL(gtav_ptx_facing, false, "GTAV",
                    "Particles: the sprites that face the camera, nearly all of them, get their corners from our own code, four sprites "
                    "at once, the same bytes as the game's; the other kinds stay with the game");

REX_EXTERN(__imp__sub_832BC9A0);

namespace gtav::ptx {
namespace {

constexpr uint32_t kDrawBuffer = 0x83C81C3C;
constexpr uint32_t kViewport = 0x83D72744;
constexpr uint32_t kWorldViewProjection = 128, kEye = 240;
constexpr uint32_t kDrawSprites = (0x831Au << 16) + 0x2138u;
constexpr uint32_t kCameraBias = 0xF03ACB8C;
constexpr float kEdge = 1.01f;
constexpr float kSlack = 0.05f;
constexpr float kNear = 0.5f;

using Vec4 = std::array<float, 4>;

float LoadFloat(uint8_t* base, uint32_t address) { return std::bit_cast<float>(uint32_t(REX_LOAD_U32(address))); }

Vec4 Load(uint8_t* base, uint32_t address) {
  Vec4 out;
  for (uint32_t i = 0; i < 4; ++i) out[i] = LoadFloat(base, address + i * 4);
  return out;
}

bool WorldIsIdentity(uint8_t* base, uint32_t viewport) {
  for (uint32_t i = 0; i < 16; ++i)
    if (LoadFloat(base, viewport + i * 4) != (i % 5 ? 0.0f : 1.0f)) return false;
  return true;
}

void ResetWorld(PPCContext& ctx, uint8_t* base) {
  const auto r3 = ctx.r3, r4 = ctx.r4, r5 = ctx.r5, r6 = ctx.r6, r7 = ctx.r7;
  __imp__sub_832BC9A0(ctx, base);
  ctx.r3 = r3;
  ctx.r4 = r4;
  ctx.r5 = r5;
  ctx.r6 = r6;
  ctx.r7 = r7;
}

struct View {
  std::array<Vec4, 5> planes;
  Vec4 eye;
  float bias;

  bool Read(PPCContext& ctx, uint8_t* base) {
    const uint32_t viewport = REX_LOAD_U32(kViewport);
    if (!WorldIsIdentity(base, viewport)) ResetWorld(ctx, base);
    std::array<Vec4, 4> row;
    for (uint32_t i = 0; i < 4; ++i) row[i] = Load(base, viewport + kWorldViewProjection + i * 16);
    eye = Load(base, viewport + kEye);
    for (uint32_t i = 0; i < 4; ++i) {
      planes[0][i] = kEdge * row[i][3] + row[i][0];
      planes[1][i] = kEdge * row[i][3] - row[i][0];
      planes[2][i] = kEdge * row[i][3] + row[i][1];
      planes[3][i] = kEdge * row[i][3] - row[i][1];
      planes[4][i] = row[i][3];
    }
    for (Vec4& plane : planes) {
      const float length = std::sqrt(plane[0] * plane[0] + plane[1] * plane[1] + plane[2] * plane[2]);
      if (!(length > 1e-4f)) return false;
      for (float& x : plane) x /= length;
      if (!(std::fabs(Distance(plane, eye)) < kSlack)) return false;
    }
    return true;
  }

  static float Distance(const Vec4& plane, const Vec4& at) {
    return plane[0] * at[0] + plane[1] * at[1] + plane[2] * at[2] + plane[3];
  }

  bool Outside(const Vec4& at, float radius) const {
    const float x = at[0] - eye[0], y = at[1] - eye[1], z = at[2] - eye[2];
    const float reach = radius + bias + kNear;
    if (!(x * x + y * y + z * z > reach * reach)) return false;
    float lowest = 0.0f;
    for (const Vec4& plane : planes) lowest = std::min(lowest, Distance(plane, at));
    return lowest < -(radius + kSlack);
  }
};

struct KnownBias {
  uint32_t rule = 0;
  uint32_t variable = 0;
};
thread_local std::array<KnownBias, 64> t_biases;

bool CameraBias(uint8_t* base, uint32_t rule, float& bias) {
  KnownBias& known = t_biases[(rule >> 4) % t_biases.size()];
  if (known.rule != rule || REX_LOAD_U32(known.variable + 8) != kCameraBias) {
    const uint32_t variables = REX_LOAD_U32(rule + 40), count = REX_LOAD_U16(rule + 44);
    uint32_t found = 0;
    for (uint32_t i = 0; i < count && !found; ++i) {
      const uint32_t variable = REX_LOAD_U32(variables + i * 4);
      if (REX_LOAD_U32(variable + 8) == kCameraBias) found = variable;
    }
    if (!found) return false;
    known = {rule, found};
  }
  bias = LoadFloat(base, known.variable + 32);
  return REX_LOAD_U8(known.variable + 20) == 0;
}

float Radius(uint8_t* base, uint32_t sprite, const Vec4& centre, bool stretched, float limit) {
  const Vec4 size = Load(base, sprite + 64);
  float up = std::max(std::fabs(size[0]), std::fabs(size[1]));
  if (stretched) {
    const Vec4 last = Load(base, sprite + 32);
    const float x = centre[0] - last[0], y = centre[1] - last[1], z = centre[2] - last[2];
    up = std::max(up, std::sqrt(x * x + y * y + z * z) + limit);
  }
  return up + std::max(std::fabs(size[2]), std::fabs(size[3]));
}

thread_local std::vector<uint32_t> t_sprites;
PPCFunc* g_draw_sprites = nullptr;

struct List {
  uint32_t first, count, next, state;

  List(uint8_t* base, uint32_t list) {
    const uint32_t buffer = REX_LOAD_U8(uint32_t(REX_LOAD_U32(kDrawBuffer)) + 2);
    first = list + (buffer + 1) * 4;
    count = list + (buffer + 5) * 4;
    next = (buffer + 2) * 4;
    state = buffer * 128 + 224;
  }
};

bool Hide(PPCContext& ctx, uint8_t* base, const List& list) {
  const uint32_t settings = ctx.r3.u32, effect = ctx.r4.u32, rule = ctx.r6.u32;
  const bool on_screen = REX_LOAD_U8(settings + 72) & 1, box = REX_LOAD_U32(rule + 340) != 0;
  View view;
  if (on_screen || box || !CameraBias(base, rule + 312, view.bias) || !view.Read(ctx, base)) return false;
  const bool stretched = REX_LOAD_U32(settings + 48) != 0;
  const float limit = std::max({std::fabs(LoadFloat(base, settings + 60)), std::fabs(LoadFloat(base, settings + 64)),
                                std::fabs(LoadFloat(base, effect + 360))});
  t_sprites.clear();
  uint32_t slot = list.first, kept = 0;
  bool skipping = false;
  for (uint32_t item = REX_LOAD_U32(slot); item;) {
    t_sprites.push_back(item);
    const uint32_t sprite = item + list.state, following = REX_LOAD_U32(item + list.next);
    const Vec4 centre = Load(base, sprite + 16);
    if (view.Outside(centre, Radius(base, sprite, centre, stretched, limit))) {
      skipping = true;
    } else {
      if (skipping) REX_STORE_U32(slot, item);
      skipping = false;
      slot = item + list.next;
      ++kept;
    }
    item = following;
  }
  if (kept == t_sprites.size()) return false;
  if (skipping) REX_STORE_U32(slot, 0);
  REX_STORE_U32(list.count, kept);
  return true;
}

void Show(uint8_t* base, const List& list, uint32_t count) {
  uint32_t slot = list.first;
  for (const uint32_t item : t_sprites) {
    REX_STORE_U32(slot, item);
    slot = item + list.next;
  }
  REX_STORE_U32(slot, 0);
  REX_STORE_U32(list.count, count);
}

void DrawSprites(PPCContext& ctx, uint8_t* base) {
  const List list(base, ctx.r5.u32);
  const uint32_t count = REX_LOAD_U32(list.count);
  const bool hidden = count && REXCVAR_GET(gtav_ptx_screen_cull) && Hide(ctx, base, list);
  const SpriteBatch batch{ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32};
  if (count && REX_LOAD_U32(list.count) && REXCVAR_GET(gtav_ptx_facing) && FacesCamera(base, batch)) DrawFacing(ctx, base, batch);
  else rex::ppc::CallGuest(g_draw_sprites, ctx, base);
  if (hidden) Show(base, list, count);
}

}  // namespace

void InstallScreenCull() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_draw_sprites = dispatcher->GetFunction(kDrawSprites);
  dispatcher->SetFunction(kDrawSprites, &DrawSprites);
}

}  // namespace gtav::ptx
