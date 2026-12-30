#include "gtav_distant_glass.h"

#include "gtav_cutscene.h"
#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/hook.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_distant_glass_no_depth, false, "GTAV",
                    "While a house's distant model fades over the near one, its panes do not write depth: they stand a "
                    "little in front of the real windows and are drawn first, so the reflections of a whole facade "
                    "vanished in one frame and came back later. Uses the game's own state for glass without depth. "
                    "Nothing changes for a model that is not fading and in a cutscene. false: as in the game");

REXCVAR_DEFINE_BOOL(gtav_distant_glass_fades_out, true, "GTAV",
                    "The panes of a distant model are gone by the time the game stops drawing the model. It stops at a fifth of "
                    "the fade: its walls are behind the near model by then, but a pane over an empty window vanished in one "
                    "frame. Nothing changes for a model that is not fading and in a cutscene. false: as in the game");

REX_EXTERN(__imp__sub_82737728);
REX_EXTERN(__imp__sub_832B9230);
REX_EXTERN(__imp__sub_835F7F60);

namespace gtav {
namespace {

using script::Load32;

constexpr uint32_t kContentsEntities = 8, kContentsCount = 12;
constexpr uint32_t kArchetype = 16, kLevelFlags = 59, kLevelShift = 5, kModelIndex = 78;
constexpr uint32_t kNear = 0, kNearWithoutDistant = 5;
constexpr uint32_t kDrawPool = 0x83E38D38u, kDrawSize = 48, kCommandDraw = 4;
constexpr uint32_t kDrawModelIndex = 36, kDrawAlpha = 38, kOpaque = 255, kNotDrawnFrom = 50;
constexpr uint32_t kBucket = 0x83E38D58u, kGlassBucket = 1;
constexpr uint32_t kListOfThread = 344, kListKind = 8, kListWithoutStates = 12;
constexpr uint32_t kDepthAndStencilWritten = 0x83B76760u, kStencilWritten = 0x83B76764u, kDepthTested = 0x83D72548u;
constexpr uint32_t kBoundDepthState = 0x83D7258Cu, kBoundStencilRef = 0x83D7254Du;

std::array<std::atomic<uint64_t>, 1024> g_distant{};

uint32_t Load16(const uint8_t* base, uint32_t a) { return uint32_t(base[a]) << 8 | base[a + 1]; }

bool Distant(uint32_t model) { return g_distant[model / 64].load(std::memory_order_relaxed) >> model % 64 & 1; }

bool ListSetsStates(const PPCContext& ctx, const uint8_t* base) {
  const uint32_t list = Load32(base, Load32(base, ctx.r13.u32) + kListOfThread);
  return !list || Load32(base, list + kListKind) != kListWithoutStates;
}

uint32_t DrawOfCommand(PPCContext& ctx, uint8_t* base) {
  ctx.r5.u64 = Load32(base, ctx.r3.u32 + kCommandDraw);
  ctx.r4.u64 = kDrawSize;
  ctx.r3.u64 = Load32(base, kDrawPool);
  __imp__sub_835F7F60(ctx, base);
  return ctx.r3.u32;
}

uint32_t FadingDistantGlass(PPCContext& ctx, uint8_t* base) {
  if (Load32(base, kBucket) != kGlassBucket) return 0;
  if (!REXCVAR_GET(gtav_distant_glass_no_depth) && !REXCVAR_GET(gtav_distant_glass_fades_out)) return 0;
  const uint32_t draw = DrawOfCommand(ctx, base);
  const bool fading = base[draw + kDrawAlpha] < kOpaque && Distant(Load16(base, draw + kDrawModelIndex)) &&
                      ListSetsStates(ctx, base) && !CutscenePlaying(base);
  return fading ? draw : 0;
}

uint8_t FadedOut(uint8_t alpha) {
  const uint32_t left = std::max<uint32_t>(alpha, kNotDrawnFrom) - kNotDrawnFrom, whole = kOpaque - kNotDrawnFrom;
  return uint8_t(kOpaque * left * left / (whole * whole));
}

uint32_t WithoutDepth(const uint8_t* base, uint32_t state) {
  return Load32(base, state == Load32(base, kDepthAndStencilWritten) ? kStencilWritten : kDepthTested);
}

void BindDepthState(PPCContext& ctx, uint8_t* base, uint32_t state) {
  ctx.r3.u64 = state;
  ctx.r4.u64 = base[kBoundStencilRef];
  __imp__sub_832B9230(ctx, base);
}

}  // namespace

void NoteDistantModels(const uint8_t* base, uint32_t contents) {
  const uint32_t entities = Load32(base, contents + kContentsEntities), count = Load32(base, contents + kContentsCount);
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entity = Load32(base, entities + 4 * i);
    if (!entity) continue;
    const uint32_t model = Load16(base, Load32(base, entity + kArchetype) + kModelIndex);
    const uint32_t level = base[entity + kLevelFlags] >> kLevelShift;
    const uint64_t bit = uint64_t(1) << model % 64;
    if (level != kNear && level != kNearWithoutDistant)
      g_distant[model / 64].fetch_or(bit, std::memory_order_relaxed);
    else
      g_distant[model / 64].fetch_and(~bit, std::memory_order_relaxed);
  }
}

}  // namespace gtav

REX_HOOK_RAW(sub_82737728) {
  const auto command = ctx.r3;
  const uint32_t draw = gtav::FadingDistantGlass(ctx, base);
  if (!draw) {
    ctx.r3 = command;
    __imp__sub_82737728(ctx, base);
    return;
  }
  uint8_t& alpha = base[draw + gtav::kDrawAlpha];
  const uint8_t given = alpha;
  const bool no_depth = REXCVAR_GET(gtav_distant_glass_no_depth);
  const uint32_t bound = gtav::Load32(base, gtav::kBoundDepthState), without_depth = gtav::WithoutDepth(base, bound);
  if (no_depth) gtav::BindDepthState(ctx, base, without_depth);
  if (REXCVAR_GET(gtav_distant_glass_fades_out)) alpha = gtav::FadedOut(given);
  ctx.r3 = command;
  __imp__sub_82737728(ctx, base);
  alpha = given;
  if (no_depth && gtav::Load32(base, gtav::kBoundDepthState) == without_depth) gtav::BindDepthState(ctx, base, bound);
}
