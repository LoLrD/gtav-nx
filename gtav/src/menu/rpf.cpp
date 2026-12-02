#include "rpf.h"

#include "crypto/rijndael-alg-fst.h"

#include <rex/system/lzx.h>

#include <cstring>
#include <fstream>

namespace gtav::menu {

namespace {

constexpr uint32_t kDirectory = 0x7FFFFF00;
constexpr uint32_t kBlock = 512;
constexpr uint32_t kLzxWindow = 0x10000;

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void DecryptBlocks(std::span<const uint8_t, 32> key, uint8_t* data, size_t size) {
  uint32_t rk[60];
  const int rounds = rijndaelKeySetupDec(rk, key.data(), 256);
  for (size_t i = 0; i + 16 <= size; i += 16) rijndaelDecrypt(rk, rounds, data + i, data + i);
}

}  // namespace

std::vector<uint8_t> StripXMemChunks(std::span<const uint8_t> data) {
  std::vector<uint8_t> raw;
  size_t at = 0;
  while (at + 2 <= data.size()) {
    size_t size;
    if (data[at] == 0xFF) {
      if (at + 5 > data.size()) break;
      size = size_t(data[at + 3]) << 8 | data[at + 4];
      at += 5;
    } else {
      size = size_t(data[at]) << 8 | data[at + 1];
      at += 2;
    }
    if (size == 0 || at + size > data.size()) break;
    raw.insert(raw.end(), data.begin() + at, data.begin() + at + size);
    at += size;
  }
  return raw;
}

std::optional<std::string> ReadRpfFile(const std::filesystem::path& rpf, std::string_view name,
                                       std::span<const uint8_t, 32> key) {
  std::ifstream in(rpf, std::ios::binary);
  uint8_t header[16];
  if (!in.read(reinterpret_cast<char*>(header), sizeof(header)) || std::memcmp(header, "RPF7", 4) != 0) return {};
  const uint32_t count = Be32(header + 4);
  const uint32_t names_size = Be32(header + 8) & 0x0FFFFFFF;
  std::vector<uint8_t> toc(size_t(count) * 16 + names_size);
  if (!count || !in.read(reinterpret_cast<char*>(toc.data()), std::streamsize(toc.size()))) return {};
  DecryptBlocks(key, toc.data(), toc.size());
  if (Be32(toc.data()) != kDirectory) return {};
  const uint8_t* names = toc.data() + size_t(count) * 16;
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* entry = toc.data() + size_t(i) * 16;
    const uint64_t word = uint64_t(Be32(entry)) << 32 | Be32(entry + 4);
    if (uint32_t(word >> 32) == kDirectory) continue;
    const uint32_t name_at = uint32_t(word & 0xFFFF);
    if (name_at >= names_size) continue;
    const char* entry_name = reinterpret_cast<const char*>(names + name_at);
    if (std::string_view(entry_name, strnlen(entry_name, names_size - name_at)) != name) continue;
    const uint32_t packed = uint32_t(word >> 16) & 0xFFFFFF;
    const uint64_t offset = ((word >> 40) & 0x7FFFFF) * kBlock;
    const uint32_t full = Be32(entry + 8);
    const bool encrypted = Be32(entry + 12) != 0;
    std::vector<uint8_t> data(packed ? packed : full);
    in.clear();
    if (!in.seekg(std::streamoff(offset)) || !in.read(reinterpret_cast<char*>(data.data()), std::streamsize(data.size())))
      return {};
    if (encrypted) DecryptBlocks(key, data.data(), data.size());
    if (!packed) return std::string(data.begin(), data.end());
    const std::vector<uint8_t> raw = StripXMemChunks(data);
    std::string text(full, '\0');
    if (lzx_decompress(raw.data(), raw.size(), text.data(), text.size(), kLzxWindow, nullptr, 0) != 0) return {};
    return text;
  }
  return {};
}

std::filesystem::path PauseMenuArchive(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  const auto update = update_root / "update.rpf";
  std::error_code error;
  return std::filesystem::exists(update, error) ? update : game_root / "common.rpf";
}

}  // namespace gtav::menu
