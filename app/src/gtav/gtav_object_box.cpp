#include "gtav_cutscene.h"
#include "gtav_guest.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <algorithm>
#include <bit>
#include <cstdint>

REXCVAR_DEFINE_DOUBLE(gtav_object_model_box, 0.5, "GTAV",
                      "An object the game makes of a map piece near the player is looked for in the view by the box of "
                      "its collision, once that is loaded, and by the box of its model before. A model that reaches "
                      "this many metres out of its collision is looked for by its own box always: the paint of a car "
                      "park, whose collision covers a corner of it, vanished when that corner left the view. Only what "
                      "is drawn changes, objects made from then on. 0 as in the game")
    .range(0, 100);

REX_EXTERN(__imp__sub_8358D5E0);

namespace gtav {
namespace {

using namespace guest;

constexpr uint32_t kModel = 16, kType = 20, kCollision = 28, kBoxFlags = 80;
constexpr uint32_t kObject = 5, kByModelBox = 0x20, kFragmentSlot = 32;
constexpr uint32_t kModelMin = 32, kModelMax = 48;
constexpr uint32_t kCollisionType = 8, kBounds = 16, kBoundsMax = 16, kBoundsMin = 32;

float Float(uint8_t* base, uint32_t at) { return std::bit_cast<float>(Get(Host(base, at))); }

bool Breaks(PPCContext ctx, uint8_t* base, uint32_t entity) {
  ctx.r1.u32 = (ctx.r1.u32 - 512) & ~15u;
  ctx.r3.u64 = entity;
  CallGuest(ctx, base, Get(Host(base, Get(Host(base, entity)) + kFragmentSlot)));
  return ctx.r3.u32 != 0;
}

float ReachOut(uint8_t* base, uint32_t entity, uint32_t collision) {
  const uint32_t model = Get(Host(base, entity + kModel));
  const uint32_t bounds = Get(Host(base, Get(Host(base, collision + kCollisionType)) + kBounds));
  float reach = 0.0f;
  for (uint32_t axis = 0; axis < 12; axis += 4)
    reach = std::max({reach, Float(base, bounds + kBoundsMin + axis) - Float(base, model + kModelMin + axis),
                      Float(base, model + kModelMax + axis) - Float(base, bounds + kBoundsMax + axis)});
  return reach;
}

bool OutgrowsCollision(PPCContext& ctx, uint8_t* base, uint32_t entity) {
  const float allowed = float(REXCVAR_GET(gtav_object_model_box));
  const uint8_t* object = Host(base, entity);
  if (allowed <= 0.0f || object[kType] != kObject || Get16(object + kBoxFlags) & kByModelBox) return false;
  const uint32_t collision = Get(object + kCollision);
  return collision && ReachOut(base, entity, collision) >= allowed && !CutscenePlaying(base) && !Breaks(ctx, base, entity);
}

void MarkByModelBox(uint8_t* base, uint32_t entity, bool on) {
  uint8_t* flags = Host(base, entity + kBoxFlags);
  Put16(flags, on ? Get16(flags) | kByModelBox : Get16(flags) & ~kByModelBox);
}

}  // namespace
}  // namespace gtav

REX_HOOK_RAW(sub_8358D5E0) {
  const uint32_t entity = ctx.r4.u32;
  const bool outgrows = gtav::OutgrowsCollision(ctx, base, entity);
  if (outgrows) gtav::MarkByModelBox(base, entity, true);
  __imp__sub_8358D5E0(ctx, base);
  if (outgrows) gtav::MarkByModelBox(base, entity, false);
}
