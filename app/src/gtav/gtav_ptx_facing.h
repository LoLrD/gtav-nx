#pragma once

#include <rex/ppc/context.h>

#include <cstdint>

namespace gtav::ptx {

struct SpriteBatch {
  uint32_t settings, effect, list, rule;
};

bool FacesCamera(uint8_t* base, const SpriteBatch& batch);
void DrawFacing(PPCContext& ctx, uint8_t* base, const SpriteBatch& batch);

}  // namespace gtav::ptx
