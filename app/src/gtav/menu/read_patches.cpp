#include "read_patches.h"

#include <algorithm>
#include <cstring>

namespace gtav::menu {

void ApplyPatches(std::span<const ReadPatch> patches, uint64_t offset, std::span<uint8_t> data) {
  const uint64_t end = offset + data.size();
  for (const ReadPatch& patch : patches) {
    const uint64_t from = std::max(patch.at, offset);
    const uint64_t to = std::min(patch.at + patch.bytes.size(), end);
    if (from < to) std::memcpy(data.data() + (from - offset), patch.bytes.data() + (from - patch.at), size_t(to - from));
  }
}

size_t ExtendRead(std::span<const ReadPatch> patches, uint64_t offset, std::span<uint8_t> buffer, size_t bytes_read) {
  const uint64_t read_end = offset + bytes_read;
  const uint64_t buffer_end = offset + buffer.size();
  uint64_t end = read_end;
  for (const ReadPatch& patch : patches) {
    const uint64_t patch_end = patch.at + patch.bytes.size();
    if (patch_end > read_end && patch.at < buffer_end) end = std::max(end, std::min(patch_end, buffer_end));
  }
  if (end == read_end) return 0;
  const std::span<uint8_t> extra = buffer.subspan(bytes_read, size_t(end - read_end));
  std::fill(extra.begin(), extra.end(), uint8_t(0));
  ApplyPatches(patches, read_end, extra);
  return size_t(end - offset);
}

uint64_t PatchedSize(std::span<const ReadPatch> patches, uint64_t size) {
  for (const ReadPatch& patch : patches) size = std::max(size, patch.at + patch.bytes.size());
  return size;
}

}  // namespace gtav::menu
