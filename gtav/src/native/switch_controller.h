#pragma once

#include "textures.h"

#include <cstdint>

namespace gtav::native {

bool ReplaceWithSwitchController(uint64_t content_hash, DecodedTexture* texture);

}  // namespace gtav::native
