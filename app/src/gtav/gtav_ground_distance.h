#pragma once

#include <cstdint>

namespace gtav {

void MapPieceLoaded(uint8_t* base, uint32_t contents);
void MapPieceUnloading(uint8_t* base, uint32_t contents);
void KeepGroundDistance(uint8_t* base, float key, float scale);

}  // namespace gtav
