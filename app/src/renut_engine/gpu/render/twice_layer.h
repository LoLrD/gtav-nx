#pragma once

#include <rex/types.h>

namespace renut::gpu {

struct HostSurface;

bool TwiceLayerWorks();
void TwiceLayerBeginLocked(u32 surface_va);
void TwiceLayerEndLocked();
void TwiceLayerForgetTargetLocked(const HostSurface *surface);

}  // namespace renut::gpu
