#include "gtav_ground_distance.h"

#include "gtav_distant_glass.h"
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

REXCVAR_DEFINE_INT32(gtav_lod_beside_edge, 10, "GTAV",
                     "With gtav_lod_scale below 1 and gtav_lod_keep_ground: a map piece stays whole while the camera is "
                     "within this many metres of its edge, as far as the game's own distance allows. The game dissolves "
                     "the last 20 m of a distance measured from the centre, so at the reduced one a piece as wide as a "
                     "flower bed stood half dissolved beside the player. 0 off")
    .range(0, 100);

REXCVAR_DEFINE_BOOL(gtav_lod_keep_night_windows, false, "GTAV",
                    "With gtav_lod_scale below 1 and gtav_lod_keep_ground: the lit windows and signs of the houses "
                    "(models of their own, shown at night) keep the game's own distance, near and distant copy alike, "
                    "so a blurred copy gives way to a sharper one as far away as in the game. The house under them is "
                    "held as far as they are: in the flat wall of its distant copy they would be hidden. From 19 to 7 "
                    "o'clock, nothing by day");

REX_EXTERN(__imp__sub_828190B8);
REX_EXTERN(__imp__sub_828302D0);

namespace gtav {
namespace {

using script::Load32;
using script::Store32;

constexpr uint32_t kContentsEntities = 8, kContentsCount = 12;
constexpr uint32_t kArchetype = 16, kContainer = 36, kTransform = 48, kDistances = 52, kParent = 60;
constexpr uint32_t kChildCount = 57, kLevelFlags = 59, kSharedDistance = 8, kLevelShift = 5, kDistantLevel = 1;
constexpr uint32_t kModelKind = 107, kModelKindShift = 3, kShownByTheHour = 3;
constexpr uint32_t kClockHour = 0x8390u << 16 | 0x1ED0u, kNightFrom = 19, kNightTo = 7;
constexpr uint32_t kArchetypeMin = 32, kArchetypeMax = 48;
constexpr uint32_t kDistanceMask = 0x1FFF, kDistanceShift = 13;
constexpr uint32_t kFixedContainer = 2;
constexpr float kEdgeMargin = 1.1f, kDissolve = 20.0f;
constexpr float kWallMargin = 0.3f, kWindowsOnHouse = 0.25f, kFar = 1e6f;

struct Hold {
  uint32_t always = 0, night = 0;
  explicit operator bool() const { return always || night; }
  uint32_t Farthest() const { return std::max(always, night); }
};

constexpr Hold kWholeDistance{.always = kDistanceMask}, kWholeAtNight{.night = kDistanceMask};

struct Distance {
  uint32_t game = 0;
  Hold hold;
};

struct Piece {
  Distance own, children;
};

struct Box {
  float low[3], high[3];
};

struct Placed {
  uint32_t entity, distance, level;
  Box box;
};

struct Group {
  Box box{{kFar, kFar, kFar}, {-kFar, -kFar, -kFar}};
  std::vector<Placed> windows, houses;
};

std::mutex g_mutex;
std::unordered_map<uint32_t, Piece> g_pieces;
std::unordered_set<uint32_t> g_contents;
std::unordered_map<uint32_t, Group> g_groups;
float g_key = 1.0f, g_scale = 1.0f;
int32_t g_beside = 0;
bool g_windows = false, g_night = false;
uint32_t g_not_found = 0;

uint32_t Load16(const uint8_t* base, uint32_t a) { return uint32_t(base[a]) << 8 | base[a + 1]; }

float LoadFloat(const uint8_t* base, uint32_t a) { return std::bit_cast<float>(Load32(base, a)); }

uint32_t OwnDistance(const uint8_t* base, uint32_t entity) {
  return Load32(base, entity + kDistances) >> kDistanceShift & kDistanceMask;
}

uint32_t ChildrenDistance(const uint8_t* base, uint32_t entity) {
  return Load32(base, entity + kDistances) & kDistanceMask;
}

uint32_t Stretched(const Distance& distance) {
  const uint32_t reach = std::max(distance.hold.always, g_night ? distance.hold.night : 0u);
  const uint32_t kept = std::min(distance.game, reach);
  return std::max(distance.game, std::min(kDistanceMask, uint32_t(float(kept) / g_scale)));
}

template <class Fn>
bool Extend(Distance& distance, Hold hold, Fn&& game_distance) {
  Hold& now = distance.hold;
  if (now.always >= hold.always && now.night >= hold.night) return false;
  if (!now) distance.game = game_distance();
  now = {std::max(now.always, hold.always), std::max(now.night, hold.night)};
  return true;
}

uint32_t Level(const uint8_t* base, uint32_t entity) { return base[entity + kLevelFlags] >> kLevelShift; }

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
  const uint32_t own = piece.own.hold ? Stretched(piece.own) : before;
  const uint32_t children = piece.children.hold ? Stretched(piece.children) : word & kDistanceMask;
  Store32(base, entity + kDistances, (word & ~(kDistanceMask << kDistanceShift | kDistanceMask)) | own << kDistanceShift | children);
  if (own != before) StoreContainerDistance(base, entity, before, own);
}

void KeepOwn(const uint8_t* base, uint32_t contents, uint32_t entity, Hold hold, std::vector<uint32_t>& changed);

void KeepChildren(const uint8_t* base, uint32_t contents, uint32_t parent, uint32_t level, Hold hold,
                  std::vector<uint32_t>& changed) {
  Piece& piece = g_pieces[parent];
  if (!Extend(piece.children, hold, [&] { return ChildrenDistance(base, parent); })) return;
  changed.push_back(parent);
  const uint32_t own = piece.own.hold ? piece.own.game : OwnDistance(base, parent);
  auto keep = [&](uint32_t among) {
    ForEachEntity(base, among, [&](uint32_t entity) {
      if (Load32(base, entity + kParent) == parent) KeepOwn(base, among, entity, hold, changed);
    });
  };
  const bool siblings = base[parent + kChildCount] > 1;
  if (siblings && contents && level <= kDistantLevel) {
    keep(contents);
  } else if (siblings) {
    for (const uint32_t among : g_contents) keep(among);
  }
  if (float(own) * g_key < float(std::min(piece.children.game, hold.Farthest())))
    KeepOwn(base, level == kDistantLevel ? contents : 0, parent, hold, changed);
}

void KeepOwn(const uint8_t* base, uint32_t contents, uint32_t entity, Hold hold, std::vector<uint32_t>& changed) {
  const uint32_t parent = Load32(base, entity + kParent);
  Piece& piece = g_pieces[entity];
  if (!Extend(piece.own, hold, [&] { return OwnDistance(base, entity); })) return;
  changed.push_back(entity);
  if (!parent) return;
  Piece& above = g_pieces[parent];
  if (above.children.hold && base[parent + kLevelFlags] & kSharedDistance) piece.own.game = above.children.game;
  KeepChildren(base, contents, parent, Level(base, entity), hold, changed);
}

void KeepShort(const uint8_t* base, uint32_t contents, std::vector<uint32_t>& changed) {
  ForEachEntity(base, contents, [&](uint32_t entity) {
    const uint32_t parent = Load32(base, entity + kParent), own = OwnDistance(base, entity);
    const auto above = g_pieces.find(parent);
    if (above != g_pieces.end() && above->second.children.hold) {
      Distance& children = above->second.children;
      if (!(base[parent + kLevelFlags] & kSharedDistance)) {
        children.game = std::max(children.game, own);
        changed.push_back(parent);
      }
      KeepOwn(base, contents, entity, children.hold, changed);
    }
    const float reduced = float(own) * g_key, reach = Reach(base, entity);
    const float beside = reach + kDissolve + float(g_beside);
    if (reduced < reach * kEdgeMargin)
      KeepOwn(base, contents, entity, kWholeDistance, changed);
    else if (g_beside && reduced < beside)
      KeepOwn(base, contents, entity, {.always = uint32_t(std::ceil(beside))}, changed);
  });
}

bool Bounds(const uint8_t* base, uint32_t entity, Box& box) {
  const uint32_t transform = Load32(base, entity + kTransform), archetype = Load32(base, entity + kArchetype);
  const uint32_t kind = Load16(base, transform + 12) & ~2u;
  float at[3], axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
  if (!Position(base, entity, at)) return false;
  if (kind == 0) {
    const float sine = LoadFloat(base, transform), cosine = LoadFloat(base, transform + 4);
    axes[0][0] = axes[1][1] = cosine, axes[0][1] = sine, axes[1][0] = -sine;
  } else if (kind == 1) {
    for (uint32_t i = 0; i < 9; ++i) axes[i / 3][i % 3] = LoadFloat(base, transform + 16 * (i / 3) + 4 * (i % 3));
  } else {
    const float x = LoadFloat(base, transform + 32), y = LoadFloat(base, transform + 36);
    const float z = LoadFloat(base, transform + 40), w = LoadFloat(base, transform + 44);
    axes[0][0] = 1 - 2 * (y * y + z * z), axes[0][1] = 2 * (x * y + z * w), axes[0][2] = 2 * (x * z - y * w);
    axes[1][0] = 2 * (x * y - z * w), axes[1][1] = 1 - 2 * (x * x + z * z), axes[1][2] = 2 * (y * z + x * w);
    axes[2][0] = 2 * (x * z + y * w), axes[2][1] = 2 * (y * z - x * w), axes[2][2] = 1 - 2 * (x * x + y * y);
  }
  for (uint32_t i = 0; i < 3; ++i) {
    box.low[i] = box.high[i] = at[i];
    for (uint32_t k = 0; k < 3; ++k) {
      const float a = axes[k][i] * LoadFloat(base, archetype + kArchetypeMin + 4 * k);
      const float b = axes[k][i] * LoadFloat(base, archetype + kArchetypeMax + 4 * k);
      box.low[i] += std::min(a, b), box.high[i] += std::max(a, b);
    }
  }
  return true;
}

bool Under(const Box& house, const Box& windows) {
  float shared = 1.0f, whole = kWindowsOnHouse;
  for (uint32_t i = 0; i < 3; ++i) {
    const float low = std::max(house.low[i], windows.low[i]), high = std::min(house.high[i], windows.high[i]);
    shared *= std::max(0.0f, high - low + 2 * kWallMargin);
    whole *= windows.high[i] - windows.low[i] + 2 * kWallMargin;
  }
  return shared > whole;
}

bool Touch(const Box& a, const Box& b) {
  for (uint32_t i = 0; i < 3; ++i)
    if (a.low[i] - b.high[i] > 2 * kWallMargin || b.low[i] - a.high[i] > 2 * kWallMargin) return false;
  return true;
}

void KeepHouses(const uint8_t* base, uint32_t contents, const Group& houses, const Group& lit,
                std::vector<uint32_t>& changed) {
  for (const Placed& windows : lit.windows) {
    if (!Touch(houses.box, windows.box)) continue;
    for (const Placed& house : houses.houses)
      if (house.level == windows.level && Under(house.box, windows.box))
        KeepOwn(base, contents, house.entity, {.night = windows.distance}, changed);
  }
}

void KeepNightWindows(const uint8_t* base, uint32_t contents, std::vector<uint32_t>& changed) {
  Group added;
  ForEachEntity(base, contents, [&](uint32_t entity) {
    Placed placed{entity, OwnDistance(base, entity), Level(base, entity), {}};
    if (placed.level > kDistantLevel || !Load32(base, entity + kParent) || !Bounds(base, entity, placed.box)) return;
    const uint32_t kind = base[Load32(base, entity + kArchetype) + kModelKind] >> kModelKindShift;
    (kind == kShownByTheHour ? added.windows : added.houses).push_back(placed);
    for (uint32_t i = 0; i < 3; ++i) {
      added.box.low[i] = std::min(added.box.low[i], placed.box.low[i]);
      added.box.high[i] = std::max(added.box.high[i], placed.box.high[i]);
    }
  });
  for (const Placed& windows : added.windows) KeepOwn(base, contents, windows.entity, kWholeAtNight, changed);
  KeepHouses(base, contents, added, added, changed);
  for (const auto& [other, group] : g_groups) {
    if (!Touch(added.box, group.box)) continue;
    KeepHouses(base, other, group, added, changed);
    KeepHouses(base, contents, added, group, changed);
  }
  if (!added.windows.empty() || !added.houses.empty()) g_groups[contents] = std::move(added);
}

void KeepLoaded(const uint8_t* base, uint32_t contents, std::vector<uint32_t>& changed) {
  KeepShort(base, contents, changed);
  if (g_windows) KeepNightWindows(base, contents, changed);
}

void StoreAll(uint8_t* base) {
  for (const auto& [entity, piece] : g_pieces) StoreDistances(base, entity, piece);
}

void Rebuild(uint8_t* base, float key, int32_t beside, bool windows) {
  g_scale = 1.0f;
  StoreAll(base);
  g_pieces.clear();
  g_groups.clear();
  g_key = key;
  g_beside = beside;
  g_windows = windows;
  std::vector<uint32_t> changed;
  if (key < 1.0f)
    for (const uint32_t contents : g_contents) KeepLoaded(base, contents, changed);
  REXLOG_INFO("[ground-distance] draw distance {}, whole within {} m of the edge: {} map pieces held farther, night windows "
              "{}", key, beside, g_pieces.size(), windows ? "too" : "not");
}

}  // namespace

void MapPieceLoaded(uint8_t* base, uint32_t contents) {
  std::lock_guard lock(g_mutex);
  g_contents.insert(contents);
  if (g_key >= 1.0f) return;
  std::vector<uint32_t> changed;
  KeepLoaded(base, contents, changed);
  for (const uint32_t entity : changed) StoreDistances(base, entity, g_pieces[entity]);
}

void MapPieceUnloading(uint8_t* base, uint32_t contents) {
  std::lock_guard lock(g_mutex);
  ForEachEntity(base, contents, [](uint32_t entity) { g_pieces.erase(entity); });
  g_groups.erase(contents);
  g_contents.erase(contents);
}

void KeepGroundDistance(uint8_t* base, float key, float scale) {
  if (!REXCVAR_GET(gtav_lod_keep_ground)) key = scale = 1.0f;
  const bool windows = REXCVAR_GET(gtav_lod_keep_night_windows);
  const int32_t beside = REXCVAR_GET(gtav_lod_beside_edge);
  const uint32_t hour = Load32(base, kClockHour);
  const bool night = hour >= kNightFrom || hour < kNightTo;
  std::lock_guard lock(g_mutex);
  if (key != g_key || beside != g_beside || windows != g_windows) Rebuild(base, key, beside, windows);
  if (scale == g_scale && (night == g_night || !windows)) return;
  g_scale = scale;
  g_night = night;
  StoreAll(base);
  REXLOG_INFO("[ground-distance] scale {}, {}: distances set for {} map pieces", scale, night ? "night" : "day",
              g_pieces.size());
}

}  // namespace gtav

REX_HOOK_RAW(sub_828190B8) {
  const uint32_t contents = ctx.r3.u32;
  __imp__sub_828190B8(ctx, base);
  gtav::MapPieceLoaded(base, contents);
  gtav::NoteDistantModels(base, contents);
}

REX_HOOK_RAW(sub_828302D0) {
  gtav::MapPieceUnloading(base, ctx.r3.u32);
  __imp__sub_828302D0(ctx, base);
}
