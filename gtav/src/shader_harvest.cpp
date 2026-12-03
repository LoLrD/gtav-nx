#include "shader_harvest.h"

#include "menu/rpf.h"

#include <rex/logging.h>

#define XXH_INLINE_ALL
#define XXH_FORCE_MEMORY_ACCESS 0
#include <xxhash.h>

#include <fmt/format.h>

#include <fstream>
#include <string>

namespace gtav::shader_harvest {

namespace {

constexpr uint32_t kContainerMagic = 0x102A1100;
constexpr uint32_t kMaxContainer = 16u << 20;

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

struct Counts {
  size_t effects = 0, found = 0, written = 0;
};

void HarvestArchive(const std::filesystem::path& archive, const std::array<uint8_t, 32>& key,
                    const std::filesystem::path& out_dir, Counts& counts) {
  std::ifstream in(archive, std::ios::binary);
  if (!in) return;
  const menu::RpfReader read = [&in](uint64_t offset, std::span<uint8_t> out) {
    in.clear();
    return bool(in.seekg(std::streamoff(offset)).read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size())));
  };
  menu::ForEachRpfFile(read, 0, key, [&](const std::string& path, const menu::RpfEntry& entry) {
    if (!path.ends_with(".fxc") || path.find("fxl_final_final/") == std::string::npos) return;
    const std::optional<std::vector<uint8_t>> data = menu::ReadRpfEntry(read, entry, key);
    if (!data) {
      REXLOG_WARN("[shaders] {} not read from {}", path, archive.filename().string());
      return;
    }
    counts.effects++;
    for (const ShaderContainer& c : FindShaderContainers(*data)) {
      counts.found++;
      const auto file = out_dir / fmt::format("{}_{:016X}.bin", c.pixel ? "ps" : "vs",
                                              XXH3_64bits(c.bytes.data(), c.bytes.size()));
      if (std::filesystem::exists(file)) continue;
      std::ofstream(file, std::ios::binary)
          .write(reinterpret_cast<const char*>(c.bytes.data()), std::streamsize(c.bytes.size()));
      counts.written++;
    }
  });
}

}  // namespace

std::vector<ShaderContainer> FindShaderContainers(std::span<const uint8_t> data) {
  std::vector<ShaderContainer> found;
  size_t at = 0;
  while (at + 12 <= data.size()) {
    const uint32_t magic = Be32(data.data() + at);
    if ((magic & ~1u) != kContainerMagic) {
      at++;
      continue;
    }
    const uint64_t size = uint64_t(Be32(data.data() + at + 4)) + Be32(data.data() + at + 8);
    if (size < 12 || size > kMaxContainer || at + size > data.size()) {
      at++;
      continue;
    }
    found.push_back({(magic & 1) == 0, data.subspan(at, size_t(size))});
    at += size_t(size);
  }
  return found;
}

size_t Harvest(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
               const std::array<uint8_t, 32>& key, const std::filesystem::path& out_dir) {
  std::filesystem::create_directories(out_dir);
  Counts counts;
  HarvestArchive(game_root / "common.rpf", key, out_dir, counts);
  HarvestArchive(update_root / "update.rpf", key, out_dir, counts);
  REXLOG_INFO("[shaders] {} shaders in {} effect files, {} new ones written to {}", counts.found, counts.effects,
              counts.written, out_dir.string());
  return counts.written;
}

}  // namespace gtav::shader_harvest
