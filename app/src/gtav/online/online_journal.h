#pragma once

#include <cstdint>

namespace gtav::online {

void StartJournal();
void KeepJournal(uint32_t frame, uint32_t players);
void EndJournal();

}  // namespace gtav::online
