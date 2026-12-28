#pragma once

#include <rex/ppc.h>

#include <cstdint>
#include <filesystem>
#include <string>

namespace gtav::menu {

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
               const std::filesystem::path& user_root);
bool PauseMenuOpen(const uint8_t* base);
void SyncPreferences(uint8_t* base);
void ShowStoryScreen(PPCContext& ctx, uint8_t* base);
int LanguageRow(const uint8_t* base);
void SetWindowText(const std::string& text);
void ApplySavedLanguage(const std::filesystem::path& user_root);

}  // namespace gtav::menu
