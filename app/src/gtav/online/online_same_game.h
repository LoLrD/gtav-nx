#pragma once

#include <rex/ppc/context.h>

#include <cstdint>

namespace gtav::online {

void KeepSameGame(PPCContext& ctx, uint8_t* base);
void CompareGames(uint8_t* base);

}  // namespace gtav::online
