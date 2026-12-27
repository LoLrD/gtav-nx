#pragma once

#include <rex/ppc.h>

#include <cstdint>

namespace gtav::online {

bool Active();
bool HasCharacter();
void InstallSaves();
void KeepProgress(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::online
