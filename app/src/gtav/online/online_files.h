#pragma once

#include <rex/logging.h>

#include <filesystem>
#include <fstream>
#include <ios>
#include <span>
#include <string>
#include <system_error>

namespace gtav::online {

inline std::filesystem::path Aside(const std::filesystem::path& path) { return path.string() + ".old"; }

inline std::filesystem::path Latest(const std::filesystem::path& path) {
  std::error_code error;
  return std::filesystem::exists(path, error) ? path : Aside(path);
}

inline bool WriteWhole(const std::filesystem::path& path, std::span<const char> data) {
  const std::filesystem::path fresh = path.string() + ".new", aside = Aside(path);
  std::error_code error;
  std::filesystem::create_directories(path.parent_path(), error);
  std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
  file.write(data.data(), std::streamsize(data.size()));
  file.close();
  if (!file) {
    REXLOG_ERROR("[online] {}: cannot write {} bytes", path.filename().string(), data.size());
    return false;
  }
  if (std::filesystem::exists(path, error)) {
    std::filesystem::remove(aside, error);
    std::filesystem::rename(path, aside, error);
  }
  std::filesystem::rename(fresh, path, error);
  if (error) {
    REXLOG_ERROR("[online] {}: cannot put the new file in place: {}", path.filename().string(), error.message());
    return false;
  }
  std::filesystem::remove(aside, error);
  return true;
}

}  // namespace gtav::online
