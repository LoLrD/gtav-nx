#pragma once

namespace gtav::settings {

inline constexpr int kFrameGenerationPerformance = 3, kFrameGenerationQuality = 4;

void Load();
void Save();
void ApplyFrameGeneration();
bool CapWithin30();
void ApplyFrameLimit();

}  // namespace gtav::settings

#include "online/online.h"
