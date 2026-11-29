// gtav - native renderer: every precompiled shader of a folder as one file with an index (<folder>.pack, made by
// tools/switch/deko3d_pack.py). A folder of thousands of files costs tens of milliseconds per open on the console's
// SD card.
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace gtav::native {

class ShaderPack {
 public:
  bool Open(const std::string& dir) {
    std::lock_guard lock(mutex_);
    if (opened_) return file_ != nullptr && dir_ == dir;
    opened_ = true;
    dir_ = dir;
    file_ = std::fopen((dir + ".pack").c_str(), "rb");
    if (!file_) return false;
    struct Entry {
      char name[44];
      uint32_t offset, size;
    };
    char magic[4];
    uint32_t count = 0;
    std::vector<Entry> entries;
    bool ok = std::fread(magic, 1, 4, file_) == 4 && std::memcmp(magic, "GDKP", 4) == 0 &&
              std::fread(&count, 4, 1, file_) == 1;
    if (ok) {
      entries.resize(count);
      ok = std::fread(entries.data(), sizeof(Entry), count, file_) == count;
    }
    if (!ok) {
      std::fclose(file_);
      file_ = nullptr;
      return false;
    }
    for (const Entry& e : entries) index_[std::string(e.name, strnlen(e.name, sizeof(e.name)))] = {e.offset, e.size};
    return true;
  }
  bool Has(const std::string& name) {
    std::lock_guard lock(mutex_);
    return index_.count(name) != 0;
  }
  bool Read(const std::string& name, std::vector<uint8_t>* data) {
    std::lock_guard lock(mutex_);
    auto it = index_.find(name);
    if (it == index_.end() || !it->second.second) return false;
    data->resize(it->second.second);
    if (std::fseek(file_, long(it->second.first), SEEK_SET) == 0 &&
        std::fread(data->data(), 1, data->size(), file_) == data->size())
      return true;
    data->clear();
    return false;
  }
  std::unordered_set<std::string> Names() {
    std::lock_guard lock(mutex_);
    std::unordered_set<std::string> names;
    for (const auto& [name, range] : index_) names.insert(name);
    return names;
  }

 private:
  std::mutex mutex_;
  bool opened_ = false;
  std::string dir_;
  FILE* file_ = nullptr;
  std::unordered_map<std::string, std::pair<uint32_t, uint32_t>> index_;
};
inline ShaderPack g_shader_pack;

inline bool ReadShaderFile(const std::string& dir, const std::string& name, std::vector<uint8_t>* data) {
  if (g_shader_pack.Open(dir)) return g_shader_pack.Read(name, data);
  FILE* f = std::fopen((dir + "/" + name).c_str(), "rb");
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  data->resize(size_t(std::max(0L, std::ftell(f))));
  std::fseek(f, 0, SEEK_SET);
  const bool read = !data->empty() && std::fread(data->data(), 1, data->size(), f) == data->size();
  std::fclose(f);
  if (!read) data->clear();
  return read;
}

inline bool ShaderFileExists(const std::string& dir, const std::string& name) {
  if (g_shader_pack.Open(dir)) return g_shader_pack.Has(name);
  std::error_code ec;
  return std::filesystem::exists(dir + "/" + name, ec);
}

}  // namespace gtav::native
