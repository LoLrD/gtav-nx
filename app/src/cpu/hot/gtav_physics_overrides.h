#pragma once

#include "gtav/gtav_nr_physics.h"

#define GTAV_PHYSICS_OVERRIDE(ID, NATIVE)                                                                       \
  namespace banjo::hot::n_##ID {                                                                                \
  inline void Native(PPCContext& ctx, uint8_t* base);                                                           \
  }                                                                                                             \
  namespace banjo::hot {                                                                                        \
  template <>                                                                                                   \
  [[gnu::always_inline]] inline bool TryCustomOverride<&n_##ID::Native>(PPCContext & ctx, uint8_t * base) {     \
    return gtav::physics::NATIVE(ctx, base);                                                                    \
  }                                                                                                             \
  }

GTAV_PHYSICS_OVERRIDE(833D1CF0, OctreeNext)
GTAV_PHYSICS_OVERRIDE(833D2A28, OctreeFirst)
GTAV_PHYSICS_OVERRIDE(833BBB78, TreeSegment)
GTAV_PHYSICS_OVERRIDE(833BBBF8, TreeSweptSphere)
GTAV_PHYSICS_OVERRIDE(833B60B0, TreePreparedSegment)
GTAV_PHYSICS_OVERRIDE(833B6170, TreePreparedSweptSphere)
GTAV_PHYSICS_OVERRIDE(833C35C8, BoxAgainstTree)
GTAV_PHYSICS_OVERRIDE(833C31F0, SeeLeaf)
GTAV_PHYSICS_OVERRIDE(833F0D00, PropagateImpulse)
GTAV_PHYSICS_OVERRIDE(833DBA18, BoxAgainstBox)

#undef GTAV_PHYSICS_OVERRIDE
