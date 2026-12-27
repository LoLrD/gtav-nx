#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gtav::photos {

constexpr size_t kMostPhotos = 96;
constexpr size_t kLargestJpeg = 0x19000;
constexpr uint32_t kPhotoWidth = 640, kPhotoHeight = 360;

struct Details {
  std::string title, description, data;
  int64_t taken = 0;
};

struct Photo {
  std::string name;
  Details details;
};

enum class Result { kDone, kFull, kNoRoom, kFailed };

int64_t LocalSeconds(int64_t seconds);
bool IsPhotoJpeg(std::span<const uint8_t> jpeg);
std::span<const uint8_t> JpegIn(std::span<const uint8_t> buffer);
bool ParseDetails(std::string_view text, Details& details);
std::vector<Photo> ListPhotos(const std::filesystem::path& folder);
std::vector<uint8_t> ReadPhoto(const std::filesystem::path& folder, const std::string& name);
Result WritePhoto(const std::filesystem::path& folder, const Details& details, std::span<const uint8_t> buffer);
Result ChangeDetails(const std::filesystem::path& folder, const std::string& name, const Details& details);
Result RemovePhoto(const std::filesystem::path& folder, const std::string& name);

}  // namespace gtav::photos
