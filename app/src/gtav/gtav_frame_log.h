#pragma once

#include <atomic>
#include <cstdint>

namespace gtav {

extern std::atomic<uint64_t> g_sound_slots;

void TickBallast(const uint8_t* base);

}  // namespace gtav
