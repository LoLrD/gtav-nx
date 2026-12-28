#pragma once

#include <rex/ppc.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gtav::online {

bool Active();
bool HasCharacter();
void BringBack(PPCContext& ctx, uint8_t* base);
std::optional<std::string> BroughtBack();
void NoteStats(std::vector<char> data);
void InstallSaves();
void KeepProgress(PPCContext& ctx, uint8_t* base);

}  // namespace gtav::online
