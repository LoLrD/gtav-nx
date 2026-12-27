#pragma once

#include <rex/ppc.h>

#include <cstdint>
#include <filesystem>

namespace gtav::menu {

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
               const std::filesystem::path& user_root);
bool PauseMenuOpen(const uint8_t* base);
void SyncPreferences(uint8_t* base);
void ShowStoryScreen(PPCContext& ctx, uint8_t* base);
void ApplySavedLanguage(const std::filesystem::path& user_root);

}  // namespace gtav::menu
