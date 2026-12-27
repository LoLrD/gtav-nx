#pragma once

#include <cstdint>
#include <string>

namespace gtav::online {

void InstallLog();
std::string Slots(uint8_t* base);
void LogSlots(uint8_t* base);

}  // namespace gtav::online
