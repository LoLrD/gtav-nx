#pragma once

#include <cstdint>

namespace gtav::adaptive {

// Once a game frame, on the main thread.
void Frame(const uint8_t* base);

// Any thread.
int Level();
float DistanceFactor();

}  // namespace gtav::adaptive
