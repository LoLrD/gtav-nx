#pragma once

namespace gtav::settings {

inline constexpr int kFrameGenerationOn = 3;

void Load();
void Save();
void ApplyFrameGeneration();
bool CapWithin30();
void ApplyFrameLimit();

}  // namespace gtav::settings

#include "online/online.h"
