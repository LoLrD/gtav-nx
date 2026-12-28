#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace renut::gpu {

void SaveTextures(std::string file, std::string about, std::vector<uint32_t> textures);

}  // namespace renut::gpu
