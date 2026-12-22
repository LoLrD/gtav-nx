#pragma once

#include "gtav/gtav_nr_physics.h"

namespace gtav {
bool TryNative834260A0(PPCContext& ctx, uint8_t* base);
}  // namespace gtav

#define GTAV_OVERRIDE(ID, NATIVE)                                                                               \
  namespace banjo::hot::n_##ID {                                                                                \
  inline void Native(PPCContext& ctx, uint8_t* base);                                                           \
  }                                                                                                             \
  namespace banjo::hot {                                                                                        \
  template <>                                                                                                   \
  [[gnu::always_inline]] inline bool TryCustomOverride<&n_##ID::Native>(PPCContext & ctx, uint8_t * base) {     \
    return gtav::NATIVE(ctx, base);                                                                             \
  }                                                                                                             \
  }

GTAV_OVERRIDE(833D1CF0, physics::OctreeNext)
GTAV_OVERRIDE(833D2A28, physics::OctreeFirst)
GTAV_OVERRIDE(833C35C8, physics::BoxAgainstTree)
GTAV_OVERRIDE(833C31F0, physics::SeeLeaf)
GTAV_OVERRIDE(834260A0, TryNative834260A0)

#undef GTAV_OVERRIDE
