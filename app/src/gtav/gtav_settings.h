#pragma once

namespace gtav::settings {

void Load();
void Save();
void ApplyFrameGeneration();
bool CapWithin30();
void ApplyFrameLimit();

}  // namespace gtav::settings

#include "online/online.h"
