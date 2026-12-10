#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace gtav::menu {

struct ReadPatch {
  uint64_t at;
  std::vector<uint8_t> bytes;
};

void ApplyPatches(std::span<const ReadPatch> patches, uint64_t offset, std::span<uint8_t> data);
size_t ExtendRead(std::span<const ReadPatch> patches, uint64_t offset, std::span<uint8_t> buffer, size_t bytes_read);
uint64_t PatchedSize(std::span<const ReadPatch> patches, uint64_t size);

}  // namespace gtav::menu
