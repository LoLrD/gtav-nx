#include "gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>

#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_far_light_bounds, false, "GTAV",
                    "The title update renumbered the groups of small far lights, but the disc's map cache still has the "
                    "places of the old numbers, and the game never compares their dates. The groups around the player "
                    "are then not loaded, and a lamp lights up in one frame when its model comes near. true: the places "
                    "of the update's groups are read from the groups themselves; needs a restart. false: as the game");

REX_EXTERN(__imp__sub_835534F0);

namespace gtav {
namespace {

using script::Load32;

constexpr uint32_t kArchives = 0x83E11390u, kUpdatePack = 0x83B50360u;
constexpr uint32_t kArchiveSize = 80, kArchiveName = 16, kArchiveDevice = 24, kArchiveFlags = 56;
constexpr uint32_t kFarLights = script::Joaat("platform:/levels/gta5/lodlights.rpf");
constexpr uint8_t kChangedSinceCache = 0x80;

void ReadFarLightPlacesAnew(uint8_t* base) {
  const uint32_t archives = Load32(base, kArchives), count = Load32(base, kArchives + 4) >> 16;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t archive = archives + kArchiveSize * i;
    if (Load32(base, archive + kArchiveName) != kFarLights || Load32(base, archive + kArchiveDevice) != kUpdatePack) continue;
    base[archive + kArchiveFlags] |= kChangedSinceCache;
    REXLOG_INFO("[far-lights] archive {} of {} comes from the title update: its places are read anew", i, count);
    return;
  }
  REXLOG_WARN("[far-lights] no archive of far lights from the title update among {}", count);
}

}  // namespace
}  // namespace gtav

REX_HOOK_RAW(sub_835534F0) {
  if (REXCVAR_GET(gtav_far_light_bounds)) gtav::ReadFarLightPlacesAnew(base);
  __imp__sub_835534F0(ctx, base);
}
