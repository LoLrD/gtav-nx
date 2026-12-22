#include "gtav_ground_distance.h"

#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_lod_keep_ground, true, "GTAV",
                    "With gtav_lod_scale below 1: a map piece larger than the reduced distance (the ground of a whole "
                    "block, measured from its centre) keeps the game's own distance, so its distant model is never "
                    "drawn under the player. Off in a cutscene and through a weapon scope with the scale itself");

REX_EXTERN(__imp__sub_828190B8);
REX_EXTERN(__imp__sub_828302D0);

namespace gtav {
namespace {

using script::Load32;
using script::Store32;

constexpr uint32_t kContentsEntities = 8, kContentsCount = 12;
constexpr uint32_t kArchetype = 16, kContainer = 36, kTransform = 48, kDistances = 52, kParent = 60;
constexpr uint32_t kChildCount = 57, kLevelFlags = 59, kSharedDistance = 8;
constexpr uint32_t kArchetypeMin = 32, kArchetypeMax = 48;
constexpr uint32_t kDistanceMask = 0x1FFF, kDistanceShift = 13;
constexpr uint32_t kFixedContainer = 2;
constexpr float kEdgeMargin = 1.1f;

struct Piece {
  uint32_t own = 0, children = 0;
  bool keep_own = false, keep_children = false;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Piece> g_pieces;
std::unordered_set<uint32_t> g_contents;
float g_key = 1.0f, g_scale = 1.0f;
uint32_t g_not_found = 0;

uint32_t Load16(const uint8_t* base, uint32_t a) { return uint32_t(base[a]) << 8 | base[a + 1]; }

float LoadFloat(const uint8_t* base, uint32_t a) { return std::bit_cast<float>(Load32(base, a)); }

uint32_t OwnDistance(const uint8_t* base, uint32_t entity) {
  return Load32(base, entity + kDistances) >> kDistanceShift & kDistanceMask;
}

uint32_t ChildrenDistance(const uint8_t* base, uint32_t entity) {
  return Load32(base, entity + kDistances) & kDistanceMask;
}

uint32_t Stretched(uint32_t distance, bool keep) {
  return keep ? std::min(kDistanceMask, uint32_t(float(distance) / g_scale)) : distance;
}

template <class Fn>
void ForEachEntity(const uint8_t* base, uint32_t contents, Fn&& fn) {
  const uint32_t entities = Load32(base, contents + kContentsEntities), count = Load32(base, contents + kContentsCount);
  for (uint32_t i = 0; i < count; ++i)
    if (const uint32_t entity = Load32(base, entities + 4 * i)) fn(entity);
}

bool Position(const uint8_t* base, uint32_t entity, float (&at)[3]) {
  const uint32_t transform = Load32(base, entity + kTransform);
  const uint32_t kind = Load16(base, transform + 12) & ~2u;
  if (kind != 0 && kind != 1 && kind != 8) return false;
  for (uint32_t i = 0; i < 3; ++i) at[i] = LoadFloat(base, transform + (kind == 1 ? 48 : 16) + 4 * i);
  return true;
}

float Reach(const uint8_t* base, uint32_t entity) {
  const uint32_t parent = Load32(base, entity + kParent), archetype = Load32(base, entity + kArchetype);
  float at[3], centre[3];
  if (!Position(base, entity, at) || !Position(base, parent ? parent : entity, centre)) return 0.0f;
  float corner = 0.0f, offset = 0.0f;
  for (uint32_t i = 0; i < 3; ++i) {
    const float side = std::max(std::abs(LoadFloat(base, archetype + kArchetypeMin + 4 * i)),
                                std::abs(LoadFloat(base, archetype + kArchetypeMax + 4 * i)));
    corner += side * side;
    offset += (at[i] - centre[i]) * (at[i] - centre[i]);
  }
  return std::sqrt(corner) + std::sqrt(offset);
}

void StoreContainerDistance(uint8_t* base, uint32_t entity, uint32_t before, uint32_t after) {
  const uint32_t container = Load32(base, entity + kContainer);
  if (!container || container & 1) return;
  const uint32_t word = Load16(base, container + 16);
  if ((word & 3) == kFixedContainer) {
    const uint32_t count = word & ~3u, data = Load32(base, container + 4);
    const uint32_t entities = data + 7 * count, distances = data + 9 * count;
    for (uint32_t i = 0; i < count >> 2; ++i) {
      if (Load32(base, entities + 4 * i) != entity) continue;
      uint8_t* at = base + distances + 2 * i;
      if ((uint32_t(at[0]) << 8 | at[1]) != before) break;
      at[0] = uint8_t(after >> 8), at[1] = uint8_t(after);
      return;
    }
  }
  if (g_not_found++ < 8)
    REXLOG_WARN("[ground-distance] entity {:08X}: distance {} not found in container {:08X} ({:04X})", entity, before,
                container, word);
}

void StoreDistances(uint8_t* base, uint32_t entity, const Piece& piece) {
  const uint32_t word = Load32(base, entity + kDistances);
  const uint32_t before = word >> kDistanceShift & kDistanceMask;
  const uint32_t own = piece.keep_own ? Stretched(piece.own, true) : before;
  const uint32_t children = piece.keep_children ? Stretched(piece.children, true) : word & kDistanceMask;
  Store32(base, entity + kDistances, (word & ~(kDistanceMask << kDistanceShift | kDistanceMask)) | own << kDistanceShift | children);
  if (own != before) StoreContainerDistance(base, entity, before, own);
}

void KeepOwn(const uint8_t* base, uint32_t entity, std::vector<uint32_t>& changed);

void KeepChildren(const uint8_t* base, uint32_t parent, std::vector<uint32_t>& changed) {
  Piece& piece = g_pieces[parent];
  if (piece.keep_children) return;
  piece.keep_children = true;
  piece.children = ChildrenDistance(base, parent);
  changed.push_back(parent);
  const uint32_t own = piece.keep_own ? piece.own : OwnDistance(base, parent);
  if (base[parent + kChildCount] > 1)
    for (const uint32_t contents : g_contents)
      ForEachEntity(base, contents, [&](uint32_t entity) {
        if (Load32(base, entity + kParent) == parent) KeepOwn(base, entity, changed);
      });
  if (float(own) * g_key < float(piece.children)) KeepOwn(base, parent, changed);
}

void KeepOwn(const uint8_t* base, uint32_t entity, std::vector<uint32_t>& changed) {
  const uint32_t parent = Load32(base, entity + kParent);
  Piece& piece = g_pieces[entity];
  if (piece.keep_own) return;
  piece.keep_own = true;
  piece.own = OwnDistance(base, entity);
  changed.push_back(entity);
  if (!parent) return;
  Piece& above = g_pieces[parent];
  if (above.keep_children && base[parent + kLevelFlags] & kSharedDistance) piece.own = above.children;
  KeepChildren(base, parent, changed);
}

void KeepShort(const uint8_t* base, uint32_t contents, std::vector<uint32_t>& changed) {
  ForEachEntity(base, contents, [&](uint32_t entity) {
    const uint32_t parent = Load32(base, entity + kParent);
    const auto kept = g_pieces.find(parent);
    const bool beside = kept != g_pieces.end() && kept->second.keep_children;
    if (beside && !(base[parent + kLevelFlags] & kSharedDistance)) {
      kept->second.children = std::max(kept->second.children, OwnDistance(base, entity));
      changed.push_back(parent);
    }
    if (beside || float(OwnDistance(base, entity)) * g_key < Reach(base, entity) * kEdgeMargin)
      KeepOwn(base, entity, changed);
  });
}

void StoreAll(uint8_t* base) {
  for (const auto& [entity, piece] : g_pieces) StoreDistances(base, entity, piece);
}

void Rebuild(uint8_t* base, float key) {
  g_scale = 1.0f;
  StoreAll(base);
  g_pieces.clear();
  g_key = key;
  std::vector<uint32_t> changed;
  if (key < 1.0f)
    for (const uint32_t contents : g_contents) KeepShort(base, contents, changed);
  REXLOG_INFO("[ground-distance] draw distance {}: {} map pieces keep the game's own distance", key, g_pieces.size());
}

}  // namespace

void MapPieceLoaded(uint8_t* base, uint32_t contents) {
  std::lock_guard lock(g_mutex);
  g_contents.insert(contents);
  if (g_key >= 1.0f) return;
  std::vector<uint32_t> changed;
  KeepShort(base, contents, changed);
  for (const uint32_t entity : changed) StoreDistances(base, entity, g_pieces[entity]);
}

void MapPieceUnloading(uint8_t* base, uint32_t contents) {
  std::lock_guard lock(g_mutex);
  ForEachEntity(base, contents, [](uint32_t entity) { g_pieces.erase(entity); });
  g_contents.erase(contents);
}

void KeepGroundDistance(uint8_t* base, float key, float scale) {
  if (!REXCVAR_GET(gtav_lod_keep_ground)) key = scale = 1.0f;
  std::lock_guard lock(g_mutex);
  if (key != g_key) Rebuild(base, key);
  if (scale == g_scale) return;
  g_scale = scale;
  StoreAll(base);
  REXLOG_INFO("[ground-distance] scale {}: distances set for {} map pieces", scale, g_pieces.size());
}

}  // namespace gtav

REX_HOOK_RAW(sub_828190B8) {
  const uint32_t contents = ctx.r3.u32;
  __imp__sub_828190B8(ctx, base);
  gtav::MapPieceLoaded(base, contents);
}

REX_HOOK_RAW(sub_828302D0) {
  gtav::MapPieceUnloading(base, ctx.r3.u32);
  __imp__sub_828302D0(ctx, base);
}
