#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

REXCVAR_DECLARE(bool, gtav_native_rewrites);
REXCVAR_DECLARE(int32_t, gtav_nr_check);
REXCVAR_DECLARE(int32_t, gtav_nr_check_delay);
REXCVAR_DEFINE_BOOL(gtav_nr_scene_list, true, "GTAV",
                    "Native walk over the entities each scene scan found, with their drawables asked for ahead "
                    "(sub_82710F08)");
REXCVAR_DEFINE_BOOL(gtav_nr_scene_ahead, true, "GTAV",
                    "Ask for the memory of the visible entities before their fades are updated (sub_8274C130)");

REX_EXTERN(__imp__sub_82710F08);
REX_EXTERN(__imp__sub_8274C130);
REX_EXTERN(sub_82210EA0);
REX_EXTERN(sub_8250EF70);
REX_EXTERN(sub_826BD488);
REX_EXTERN(sub_82764E20);
REX_EXTERN(sub_8281CCF0);

namespace {

using namespace gtav::guest;
using Clock = std::chrono::steady_clock;

constexpr uint32_t kGroup = 16;
constexpr uint32_t kFirstBatch = 14001;
constexpr uint32_t kWalkFrame = 208, kHandle = 80;
constexpr uint32_t kRequests = 0x83925C30u, kRequestFlags = 0x83926590u;
constexpr uint32_t kModules = 0x83DE00F4u;
constexpr uint32_t kFrameStamp = 0x83B4F6E0u;
constexpr uint32_t kListNew = 0x83E2B8FCu, kListReady = 0x83E2B904u, kListExtra = 0x83E2B90Cu;
constexpr uint32_t kEntriesEnd = 112000;
constexpr uint32_t kPhaseBits = 0xFFFFFF;

enum EntityField : uint32_t {
  kType = 20,
  kChanges = 21,
  kFlags = 24,
  kHandler = 40,
  kExtension = 44,
  kModel = 48,
  kParent = 60,
  kRender = 64,
  kStamp = 84
};

struct Walk {
  uint32_t scene;
  uint32_t phases;
  uint32_t stamp;
  uint32_t flags;
};

template <class Probe>
bool Append(PPCContext& ctx, uint8_t* base, uint32_t list, uint32_t value, Probe& probe) {
  uint8_t* head = Host(base, list);
  const uint32_t count = Get16(head + 4);
  uint32_t slot;
  if (count == Get16(head + 6)) [[unlikely]] {
    if constexpr (Probe::kStops) return false;
    ctx.r3.u64 = list;
    ctx.r4.u64 = 16;
    sub_82764E20(ctx, base);
    slot = ctx.r3.u32;
  } else {
    slot = Get(head) + (count << 2);
    probe.Write(head + 4, 2);
    Put16(head + 4, count + 1);
    Mark(base, list + 4, 2);
  }
  uint8_t* p = Host(base, slot);
  probe.Write(p, 4);
  Put(p, value);
  Mark(base, slot, 4);
  return true;
}

bool Removed(PPCContext& ctx, uint8_t* base, const Walk& walk, uint32_t entry, uint32_t entity) {
  uint8_t* e = Host(base, entry);
  uint8_t* o = Host(base, entity);
  ctx.r3.u64 = walk.scene;
  ctx.r4.u64 = entity;
  ctx.r5.u64 = (Get(e + 8) & walk.phases & kPhaseBits) != 0;
  sub_826BD488(ctx, base);
  if (!ctx.r3.u8) return false;
  Put(e, 0);
  Mark(base, entry, 4);
  if (o[kChanges] & 4) {
    ctx.r3.u64 = ctx.r1.u32 + kHandle;
    ctx.r4.u64 = entity;
    sub_82210EA0(ctx, base);
    ctx.r4.u64 = 1;
    sub_8250EF70(ctx, base);
    o[kChanges] &= uint8_t(~4u);
    Mark(base, entity + kChanges, 1);
  }
  if (Get(o + kHandler) && Get(o + kRender) & 1u << 26) {
    ctx.r3.u64 = entity;
    CallGuest(ctx, base, Get(Host(base, Get(o)) + 176));
  }
  return true;
}

template <class Probe>
bool Requested(uint8_t* base, const Walk& walk, const uint8_t* o, uint32_t handler, Probe& probe) {
  if (o[kType] == 3 || o[kType] == 4) return true;
  if (!handler) return false;
  const uint32_t drawable = Get(Host(base, handler) + 8);
  if (!drawable) return true;
  uint8_t* d = Host(base, drawable);
  probe.Write(d + 8, 4);
  Put(d + 8, walk.stamp);
  Mark(base, drawable + 8, 4);
  const uint32_t module = Get(Host(base, kModules)) + (Get(d + 12) << 3);
  return (Get(Host(base, module) + 4) & 0x71) != 0;
}

bool HasDrawable(uint8_t* base, const uint8_t* o) {
  const uint32_t handler = Get(o + kHandler);
  if (!handler) return true;
  const uint32_t owner = Get(Host(base, handler) + 4);
  if (!owner || !Get(Host(base, owner))) return true;
  const uint32_t extension = Get(o + kExtension);
  const uint32_t shown = extension ? Get(Host(base, extension) + 52) : 0;
  if (!shown) return false;
  const uint8_t* s = Host(base, shown);
  return (Get(s + 72) & 15) >= 2 && Get(s);
}

template <class Probe>
bool Visit(PPCContext& ctx, uint8_t* base, const Walk& walk, uint32_t entry, Probe& probe) {
  uint8_t* const e = Host(base, entry);
  const uint32_t entity = Get(e);
  uint8_t* const o = Host(base, entity);
  const uint32_t handler = Get(o + kHandler);
  if (Get(o + kFlags) >> 20 & 1) [[unlikely]] {
    if constexpr (Probe::kStops) return false;
    if (Removed(ctx, base, walk, entry, entity)) return true;
  }
  if (!Requested(base, walk, o, handler, probe)) [[unlikely]] {
    if constexpr (Probe::kStops) return false;
    ctx.r3.u64 = kRequests;
    ctx.r4.u64 = entry;
    ctx.r5.u64 = entity;
    ctx.r6.u64 = handler;
    ctx.r7.u64 = walk.stamp;
    ctx.r8.u64 = walk.flags;
    sub_8281CCF0(ctx, base);
  }
  if (!(Get(e + 8) & walk.phases & kPhaseBits)) return true;
  const uint32_t type = o[kType];
  if (type > 1 && type < 6) {
    probe.Write(o + kStamp, 1);
    o[kStamp] = base[kFrameStamp];
    Mark(base, entity + kStamp, 1);
  }
  if (type == 11 || !(Get(o + kFlags) >> 8 & 1)) return true;
  if (HasDrawable(base, o)) return Append(ctx, base, kListReady, entity, probe);
  if constexpr (Probe::kStops) return false;
  ctx.r3.u64 = entity;
  ctx.r4.u64 = 1;
  CallGuest(ctx, base, Get(Host(base, Get(o)) + 232));
  if (ctx.r3.s32 && !Append(ctx, base, kListExtra, entity, probe)) return false;
  return Append(ctx, base, kListNew, entity, probe);
}

inline void Near(const uint8_t* p) { __builtin_prefetch(p, 0, 3); }
inline void Far(const uint8_t* p) { __builtin_prefetch(p, 0, 2); }

void AskForGroup(uint8_t* base, uint32_t entry, uint32_t count) {
  std::array<const uint8_t*, kGroup> at;
  const uint8_t* e = Host(base, entry);
  for (uint32_t i = 0; i < count; ++i) {
    at[i] = Host(base, Get(e + 16 * i));
    Near(at[i] + 16);
    Near(at[i] + kStamp);
  }
  uint32_t chased = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t type = at[i][kType], handler = Get(at[i] + kHandler);
    if (!handler || type == 3 || type == 4) continue;
    at[chased] = Host(base, handler);
    Near(at[chased++]);
  }
  uint32_t drawables = 0;
  for (uint32_t i = 0; i < chased; ++i) {
    const uint32_t drawable = Get(at[i] + 8);
    if (!drawable) continue;
    at[drawables] = Host(base, drawable);
    __builtin_prefetch(at[drawables++] + 8, 1, 3);
  }
  const uint32_t modules = Get(Host(base, kModules));
  for (uint32_t i = 0; i < drawables; ++i) Near(Host(base, modules + (Get(at[i] + 12) << 3)));
}

struct Stats {
  uint64_t visits = 0, compared = 0, skipped = 0, different = 0;
};

void CheckVisit(PPCContext& ctx, uint8_t* base, const Walk& walk, uint32_t index, uint32_t entry) {
  static Stats stats;
  thread_local Undo undo;
  struct Region {
    uint8_t* at;
    uint32_t size;
  };
  ++stats.visits;
  const uint32_t entity = Get(Host(base, entry)), handler = Get(Host(base, entity) + kHandler);
  std::vector<Region> regions{{Host(base, entry), 16}, {Host(base, entity), 96}, {Host(base, kListNew), 24}};
  if (handler)
    if (const uint32_t drawable = Get(Host(base, handler) + 8)) regions.push_back({Host(base, drawable), 32});
  for (const uint32_t list : {kListNew, kListReady, kListExtra}) {
    const uint8_t* head = Host(base, list);
    if (Get16(head + 4) != Get16(head + 6)) regions.push_back({Host(base, Get(head) + 4 * Get16(head + 4)), 4});
  }
  PPCContext mine = ctx;
  const bool whole = Visit(mine, base, walk, entry, undo);
  std::vector<uint8_t> after;
  for (const Region& r : regions) after.insert(after.end(), r.at, r.at + r.size);
  undo.Restore();
  uint8_t* batch = Host(base, walk.scene + ((index + kFirstBatch) << 3));
  std::array<uint8_t, 8> saved;
  std::memcpy(saved.data(), batch, 8);
  Put(batch, entry);
  Put(batch + 4, 1);
  const uint32_t frame = ctx.r1.u32;
  ctx.r1.u64 = frame + kWalkFrame;
  ctx.r3.u64 = walk.scene;
  ctx.r4.u64 = index;
  ctx.r5.u64 = walk.phases;
  ctx.r6.u64 = walk.stamp;
  __imp__sub_82710F08(ctx, base);
  ctx.r1.u64 = frame;
  std::memcpy(batch, saved.data(), 8);
  if (whole) {
    ++stats.compared;
    size_t o = 0;
    for (const Region& r : regions) {
      if (std::memcmp(r.at, after.data() + o, r.size)) {
        uint32_t k = 0;
        while (r.at[k] == after[o + k]) ++k;
        if (++stats.different <= 40)
          REXLOG_WARN("[scene-list] DIFFERENCE entity {:08X} type {} at {:08X}: {:02X}, native {:02X}", entity,
                      Host(base, entity)[kType], uint32_t(r.at - base) + k, r.at[k], after[o + k]);
        break;
      }
      o += r.size;
    }
  } else {
    ++stats.skipped;
  }
  static Clock::time_point reported = Clock::now();
  if (stats.visits % 256 || Clock::now() - reported < std::chrono::seconds(10)) return;
  reported = Clock::now();
  REXLOG_INFO("[scene-list] {} entities, {} compared, {} with a call that cannot be repeated, {} differences",
              stats.visits, stats.compared, stats.skipped, stats.different);
}

bool CheckNow() {
  static const Clock::time_point started = Clock::now();
  return REXCVAR_GET(gtav_nr_check) > 0 &&
         Clock::now() - started >= std::chrono::seconds(REXCVAR_GET(gtav_nr_check_delay));
}

void WalkScene(PPCContext& ctx, uint8_t* base) {
  const uint32_t index = ctx.r4.u32;
  const Walk walk{ctx.r3.u32, ctx.r5.u32, ctx.r6.u32, Get(Host(base, kRequestFlags))};
  const uint8_t* batch = Host(base, walk.scene + ((index + kFirstBatch) << 3));
  uint32_t entry = Get(batch);
  const uint32_t end = entry + (Get(batch + 4) << 4);
  const uint32_t caller = ctx.r1.u32;
  ctx.r1.u64 = caller - kWalkFrame;
  Put(Host(base, caller - kWalkFrame), caller);
  if (CheckNow()) [[unlikely]] {
    for (; entry != end; entry += 16) CheckVisit(ctx, base, walk, index, entry);
  } else {
    Plain probe;
    while (entry != end) {
      const uint32_t count = std::min((end - entry) >> 4, kGroup);
      AskForGroup(base, entry, count);
      for (uint32_t i = 0; i < count; ++i, entry += 16) Visit(ctx, base, walk, entry, probe);
    }
  }
  ctx.r1.u64 = caller;
}

void AskForScene(uint8_t* base, uint32_t scene) {
  const uint32_t end = Get(Host(base, scene + kEntriesEnd));
  if (end < scene || end - scene > kEntriesEnd) return;
  std::array<const uint8_t*, kGroup> at;
  for (uint32_t entry = scene; entry < end;) {
    uint32_t count = 0;
    for (; entry < end && count < kGroup; entry += 16) {
      const uint8_t* e = Host(base, entry);
      if (Get(e + 12) & 1u << 20) continue;
      at[count] = Host(base, Get(e));
      Near(at[count] + 16);
      Near(at[count++] + kRender);
    }
    for (uint32_t i = 0; i < count; ++i) {
      Far(Host(base, Get(at[i] + kModel)));
      if (const uint32_t parent = Get(at[i] + kParent)) Far(Host(base, parent) + kModel);
    }
  }
}

}  // namespace

REX_HOOK_RAW(sub_82710F08) {
  if (REXCVAR_GET(gtav_nr_scene_list) && REXCVAR_GET(gtav_native_rewrites)) [[likely]] {
    WalkScene(ctx, base);
    return;
  }
  __imp__sub_82710F08(ctx, base);
}

REX_HOOK_RAW(sub_8274C130) {
  if (REXCVAR_GET(gtav_nr_scene_ahead) && REXCVAR_GET(gtav_native_rewrites)) AskForScene(base, ctx.r3.u32);
  __imp__sub_8274C130(ctx, base);
}
