#include "gtav_ground_distance.h"

#include <rex/hook.h>

#include <mutex>
#include <unordered_set>

REX_EXTERN(__imp__sub_828190B8);
REX_EXTERN(__imp__sub_828302D0);

namespace gtav {
namespace {

std::mutex g_mutex;
std::unordered_set<uint32_t> g_contents;

}  // namespace

void MapPieceLoaded(uint8_t*, uint32_t contents) {
  std::lock_guard lock(g_mutex);
  g_contents.insert(contents);
}

void MapPieceUnloading(uint8_t*, uint32_t contents) {
  std::lock_guard lock(g_mutex);
  g_contents.erase(contents);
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
