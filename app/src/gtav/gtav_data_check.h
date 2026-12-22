#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>

namespace gtav {

std::string MissingGameData(const std::filesystem::path& game, const std::filesystem::path& update,
                            const std::filesystem::path& user, const std::filesystem::path& cache);
void StopOnCutArchive(const std::filesystem::path& game, const std::filesystem::path& user,
                      std::span<const uint8_t, 32> archive_key);

}  // namespace gtav
