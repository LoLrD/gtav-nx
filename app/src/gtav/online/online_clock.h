#pragma once

#include <cstdint>

namespace gtav::online {

void HoldClock(uint8_t* base);
void ReleaseClock(uint8_t* base);

}  // namespace gtav::online
