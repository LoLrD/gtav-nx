#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <vector>

namespace gtav::shader_harvest {

struct ShaderContainer {
  bool pixel;
  std::span<const uint8_t> bytes;
};

std::vector<ShaderContainer> FindShaderContainers(std::span<const uint8_t> data);
size_t Harvest(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
               const std::array<uint8_t, 32>& key, const std::filesystem::path& out_dir);

}  // namespace gtav::shader_harvest
