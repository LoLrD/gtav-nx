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
constexpr uint64_t kMaxBlock = 0x7FFFFF;

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void StoreBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

void DecryptBlocks(std::span<const uint8_t, 32> key, uint8_t* data, size_t size) {
  uint32_t rk[60];
  const int rounds = rijndaelKeySetupDec(rk, key.data(), 256);
  for (size_t i = 0; i + 16 <= size; i += 16) rijndaelDecrypt(rk, rounds, data + i, data + i);
}

struct Toc {
  uint64_t base;
  uint32_t count;
  uint32_t names_size;
  std::vector<uint8_t> bytes;

  const uint8_t* Entry(uint32_t i) const { return bytes.data() + size_t(i) * 16; }
  bool IsDirectory(uint32_t i) const { return Be32(Entry(i)) == kDirectory; }

  std::string_view Name(uint32_t i) const {
    const uint32_t at = IsDirectory(i) ? Be32(Entry(i) + 4) : Be32(Entry(i) + 4) & 0xFFFF;
    if (at >= names_size) return {};
    const char* name = reinterpret_cast<const char*>(bytes.data() + size_t(count) * 16 + at);
    return std::string_view(name, strnlen(name, names_size - at));
  }

  RpfEntry File(uint32_t i) const {
    const uint8_t* entry = Entry(i);
    const uint64_t word = uint64_t(Be32(entry)) << 32 | Be32(entry + 4);
    const uint32_t block = uint32_t(word >> 40) & 0x7FFFFF;
    return {base + 16 + uint64_t(i) * 16,
            base + uint64_t(block) * kBlock,
            block,
            uint32_t(word & 0xFFFF),
            uint32_t(word >> 16) & 0xFFFFFF,
            Be32(entry + 8),
            Be32(entry + 12) != 0};
  }
};

std::optional<Toc> ReadToc(const RpfReader& read, uint64_t base, std::span<const uint8_t, 32> key) {
  uint8_t header[16];
  if (!read(base, header) || std::memcmp(header, "RPF7", 4) != 0) return {};
  Toc toc{base, Be32(header + 4), Be32(header + 8) & 0x0FFFFFFF, {}};
  if (!toc.count) return {};
  toc.bytes.resize(size_t(toc.count) * 16 + toc.names_size);
  if (!read(base + 16, toc.bytes)) return {};
  DecryptBlocks(key, toc.bytes.data(), toc.bytes.size());
  if (!toc.IsDirectory(0)) return {};
  return toc;
}

std::optional<uint32_t> FindChild(const Toc& toc, uint32_t directory, std::string_view name) {
  const uint32_t first = Be32(toc.Entry(directory) + 8);
  const uint32_t count = Be32(toc.Entry(directory) + 12);
  if (first > toc.count || count > toc.count - first) return {};
  for (uint32_t i = first; i < first + count; ++i)
    if (toc.Name(i) == name) return i;
  return {};
}

std::vector<uint8_t> EncryptedEntry(uint64_t word, uint32_t full, bool encrypted, std::span<const uint8_t, 32> key) {
  std::vector<uint8_t> entry(16);
  StoreBe32(entry.data(), uint32_t(word >> 32));
  StoreBe32(entry.data() + 4, uint32_t(word));
  StoreBe32(entry.data() + 8, full);
  StoreBe32(entry.data() + 12, encrypted ? 1 : 0);
  uint32_t rk[60];
  const int rounds = rijndaelKeySetupEnc(rk, key.data(), 256);
  rijndaelEncrypt(rk, rounds, entry.data(), entry.data());
  return entry;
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

std::optional<RpfEntry> FindRpfEntry(const RpfReader& read, uint64_t base, std::string_view path,
                                     std::span<const uint8_t, 32> key) {
  const std::optional<Toc> toc = ReadToc(read, base, key);
  if (!toc) return {};
  uint32_t directory = 0;
  while (true) {
    const size_t slash = path.find('/');
    const std::string_view part = path.substr(0, slash);
    const std::optional<uint32_t> child = FindChild(*toc, directory, part);
    if (!child) return {};
    if (slash == std::string_view::npos) {
      if (toc->IsDirectory(*child)) return {};
      return toc->File(*child);
    }
    path.remove_prefix(slash + 1);
    if (toc->IsDirectory(*child)) {
      directory = *child;
      continue;
    }
    const RpfEntry archive = toc->File(*child);
    if (!part.ends_with(".rpf") || archive.packed || archive.encrypted) return {};
    return FindRpfEntry(read, archive.data_at, path, key);
  }
}

void ForEachRpfFile(const RpfReader& read, uint64_t base, std::span<const uint8_t, 32> key,
                    const std::function<void(const std::string& path, const RpfEntry& entry)>& visit) {
  const std::optional<Toc> toc = ReadToc(read, base, key);
  if (!toc) return;
  const std::function<void(uint32_t, const std::string&)> walk = [&](uint32_t directory, const std::string& prefix) {
    const uint32_t first = Be32(toc->Entry(directory) + 8);
    const uint32_t count = Be32(toc->Entry(directory) + 12);
    if (first > toc->count || count > toc->count - first) return;
    for (uint32_t i = first; i < first + count; ++i) {
      const std::string path = prefix + std::string(toc->Name(i));
      if (toc->IsDirectory(i)) {
        walk(i, path + "/");
        continue;
      }
      const RpfEntry entry = toc->File(i);
      visit(path, entry);
      if (path.ends_with(".rpf") && !entry.packed && !entry.encrypted)
        ForEachRpfFile(read, entry.data_at, key,
                       [&](const std::string& inner, const RpfEntry& e) { visit(path + "/" + inner, e); });
    }
  };
  walk(0, "");
}

std::optional<std::vector<uint8_t>> ReadRpfEntry(const RpfReader& read, const RpfEntry& entry,
                                                 std::span<const uint8_t, 32> key) {
  std::vector<uint8_t> data(entry.packed ? entry.packed : entry.full);
  if (!read(entry.data_at, data)) return {};
  if (entry.encrypted) DecryptBlocks(key, data.data(), data.size());
  if (!entry.packed) return data;
  const std::vector<uint8_t> raw = StripXMemChunks(data);
  std::vector<uint8_t> out(entry.full);
  if (lzx_decompress(raw.data(), raw.size(), out.data(), out.size(), kLzxWindow, nullptr, 0) != 0) return {};
  return out;
}

std::optional<std::string> ReadRpfFile(const std::filesystem::path& rpf, std::string_view name,
                                       std::span<const uint8_t, 32> key) {
  std::ifstream in(rpf, std::ios::binary);
  const RpfReader read = [&in](uint64_t offset, std::span<uint8_t> out) {
    in.clear();
    return bool(in.seekg(std::streamoff(offset)).read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size())));
  };
  const std::optional<Toc> toc = ReadToc(read, 0, key);
  if (!toc) return {};
  for (uint32_t i = 0; i < toc->count; ++i) {
    if (toc->IsDirectory(i) || toc->Name(i) != name) continue;
    const std::optional<std::vector<uint8_t>> data = ReadRpfEntry(read, toc->File(i), key);
    if (!data) return {};
    return std::string(data->begin(), data->end());
  }
  return {};
}

std::vector<ReadPatch> RelocateRpfEntry(const RpfEntry& archive, const RpfEntry& file, std::vector<uint8_t> data,
                                        uint64_t file_size, std::span<const uint8_t, 32> key) {
  const uint64_t at = (file_size + kBlock - 1) / kBlock * kBlock;
  if (archive.packed || at < archive.data_at || (at - archive.data_at) / kBlock > kMaxBlock) return {};
  const uint64_t archive_size = at + data.size() - archive.data_at;
  if (archive_size > UINT32_MAX) return {};
  std::vector<ReadPatch> patches;
  patches.push_back({archive.toc_at, EncryptedEntry(uint64_t(archive.block) << 40 | archive.name_offset,
                                                    uint32_t(archive_size), archive.encrypted, key)});
  patches.push_back({file.toc_at, EncryptedEntry((at - archive.data_at) / kBlock << 40 | file.name_offset,
                                                 uint32_t(data.size()), false, key)});
  patches.push_back({at, std::move(data)});
  return patches;
}

std::filesystem::path PauseMenuArchive(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  const auto update = update_root / "update.rpf";
  std::error_code error;
  return std::filesystem::exists(update, error) ? update : game_root / "common.rpf";
}

}  // namespace gtav::menu
