#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gtav::menu {

std::vector<uint8_t> StripXMemChunks(std::span<const uint8_t> data);
std::optional<std::string> ReadRpfFile(const std::filesystem::path& rpf, std::string_view name,
                                       std::span<const uint8_t, 32> key);
std::filesystem::path PauseMenuArchive(const std::filesystem::path& game_root, const std::filesystem::path& update_root);

}  // namespace gtav::menu
