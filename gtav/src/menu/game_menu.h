#pragma once

#include <cstdint>
#include <filesystem>

namespace gtav::menu {

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root);
void ApplySavedLanguage();
void ApplyLook();
void HarvestShadersWhenReady(const std::filesystem::path& out_dir);
void SyncPreferences(uint8_t* base);

}  // namespace gtav::menu
