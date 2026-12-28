#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace gtav::online {

struct SavedFile {
  std::string name;
  std::vector<char> data;
};

std::filesystem::path CharacterFolder(const std::filesystem::path& online);
std::vector<char> ReadWhole(const std::filesystem::path& path);
std::optional<std::string> BringCharacterBack(const std::filesystem::path& online);
void KeepCharacterCopy(const std::filesystem::path& online, const std::vector<SavedFile>& files, const std::string& today);

}  // namespace gtav::online
