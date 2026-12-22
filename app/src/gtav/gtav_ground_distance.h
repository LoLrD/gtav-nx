#pragma once

#include <cstdint>

namespace gtav {

void MapPieceLoaded(uint8_t* base, uint32_t contents);
void MapPieceUnloading(uint8_t* base, uint32_t contents);

}  // namespace gtav
