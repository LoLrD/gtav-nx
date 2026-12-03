#pragma once

#include "read_patches.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gtav::menu {

struct RpfEntry {
  uint64_t toc_at;
  uint64_t data_at;
  uint32_t block;
  uint32_t name_offset;
  uint32_t packed;
  uint32_t full;
  bool encrypted;
};

using RpfReader = std::function<bool(uint64_t offset, std::span<uint8_t> out)>;

std::vector<uint8_t> StripXMemChunks(std::span<const uint8_t> data);
std::optional<std::string> ReadRpfFile(const std::filesystem::path& rpf, std::string_view name,
                                       std::span<const uint8_t, 32> key);
std::filesystem::path PauseMenuArchive(const std::filesystem::path& game_root, const std::filesystem::path& update_root);
std::optional<RpfEntry> FindRpfEntry(const RpfReader& read, uint64_t base, std::string_view path,
                                     std::span<const uint8_t, 32> key);
std::optional<std::vector<uint8_t>> ReadRpfEntry(const RpfReader& read, const RpfEntry& entry,
                                                 std::span<const uint8_t, 32> key);
void ForEachRpfFile(const RpfReader& read, uint64_t base, std::span<const uint8_t, 32> key,
                    const std::function<void(const std::string& path, const RpfEntry& entry)>& visit);
std::vector<ReadPatch> RelocateRpfEntry(const RpfEntry& archive, const RpfEntry& file, std::vector<uint8_t> data,
                                        uint64_t file_size, std::span<const uint8_t, 32> key);

}  // namespace gtav::menu
