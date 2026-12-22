#pragma once

#include <cstdint>
#include <filesystem>

namespace gtav::menu {

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
               const std::filesystem::path& user_root);
void SyncPreferences(uint8_t* base);
void ApplySavedLanguage();

}  // namespace gtav::menu
