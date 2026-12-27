#include "gtav_photo_files.h"

#include <inja/third_party/include/nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iterator>
#include <optional>
#include <system_error>
#include <utility>

namespace gtav::photos {

namespace {

namespace fs = std::filesystem;
using Json = nlohmann::json;

constexpr size_t kHeadBytes = 4096;
constexpr size_t kLongestName = 40, kMostLetters = 39, kLongestData = 1024, kLargestDetails = 8192;
constexpr uint64_t kSpareBytes = 64 << 10;
constexpr std::string_view kPicture = ".jpg", kDetails = ".json", kFresh = ".new";

fs::path FileOf(const fs::path& folder, const std::string& name, std::string_view ending) {
  return folder / (name + std::string(ending));
}

bool IsName(const std::string& name) {
  return !name.empty() && name.size() <= kLongestName &&
         std::ranges::all_of(name, [](unsigned char c) { return std::isalnum(c) || c == '-' || c == '_'; });
}

std::string ShownText(std::string text) {
  std::ranges::replace_if(text, [](unsigned char c) { return c < 0x20 || c == 0x7F; }, ' ');
  size_t letters = 0;
  for (size_t at = 0; at < text.size(); ++at) {
    const auto byte = static_cast<unsigned char>(text[at]);
    if ((byte & 0xC0) == 0x80) continue;
    letters += byte >= 0xF0 ? 2 : 1;
    if (letters > kMostLetters) text.resize(at);
  }
  return text;
}

bool StartsAsPhoto(std::span<const uint8_t> head) {
  if (head.size() < 4 || head[0] != 0xFF || head[1] != 0xD8) return false;
  for (size_t at = 2; at + 9 < head.size();) {
    if (head[at] != 0xFF) return false;
    const uint8_t marker = head[at + 1];
    const size_t length = size_t(head[at + 2]) << 8 | head[at + 3];
    if (length < 2) return false;
    if (marker == 0xC0 || marker == 0xC1)
      return head[at + 4] == 8 && (uint32_t(head[at + 5]) << 8 | head[at + 6]) == kPhotoHeight &&
             (uint32_t(head[at + 7]) << 8 | head[at + 8]) == kPhotoWidth && head[at + 9] == 3;
    if ((marker & 0xF0) == 0xC0 && marker != 0xC4 && marker != 0xC8 && marker != 0xCC) return false;
    if (marker == 0xD9 || marker == 0xDA) return false;
    at += 2 + length;
  }
  return false;
}

bool EndsAsJpeg(std::span<const uint8_t> tail) {
  return tail.size() >= 2 && tail[tail.size() - 2] == 0xFF && tail[tail.size() - 1] == 0xD9;
}

std::vector<uint8_t> ReadBytes(const fs::path& path, size_t most) {
  std::error_code error;
  const uintmax_t size = fs::file_size(path, error);
  if (error || size > most) return {};
  std::vector<uint8_t> bytes(static_cast<size_t>(size));
  std::ifstream file(path, std::ios::binary);
  file.read(reinterpret_cast<char*>(bytes.data()), std::streamsize(size));
  if (!file) bytes.clear();
  return bytes;
}

bool LooksLikePhoto(const fs::path& path) {
  std::error_code error;
  const uintmax_t size = fs::file_size(path, error);
  if (error || size < 4 || size > kLargestJpeg) return false;
  std::vector<uint8_t> head(std::min<size_t>(size, kHeadBytes));
  std::array<uint8_t, 2> tail{};
  std::ifstream file(path, std::ios::binary);
  file.read(reinterpret_cast<char*>(head.data()), std::streamsize(head.size()));
  file.seekg(-std::streamoff(tail.size()), std::ios::end);
  file.read(reinterpret_cast<char*>(tail.data()), std::streamsize(tail.size()));
  return file && StartsAsPhoto(head) && EndsAsJpeg(tail);
}

std::optional<Details> ReadDetails(const fs::path& path) {
  const std::vector<uint8_t> text = ReadBytes(path, kLargestDetails);
  Details details;
  if (!ParseDetails({reinterpret_cast<const char*>(text.data()), text.size()}, details)) return std::nullopt;
  return details;
}

std::string TextOf(const Details& details) {
  Json data = Json::parse(details.data, nullptr, false);
  if (!data.is_object()) return {};
  const Json all{{"title", details.title},
                 {"description", details.description},
                 {"taken", details.taken},
                 {"data", std::move(data)}};
  return all.dump(2, ' ', false, Json::error_handler_t::replace) + '\n';
}

bool WriteBytes(const fs::path& path, const void* bytes, size_t size) {
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file.write(static_cast<const char*>(bytes), std::streamsize(size));
  file.close();
  return bool(file);
}

bool HasRoom(const fs::path& folder, uint64_t bytes) {
  std::error_code error;
  const fs::space_info space = fs::space(folder, error);
  return error || space.available >= bytes + kSpareBytes;
}

void FinishChange(const fs::path& folder, const std::string& name) {
  std::error_code error;
  const fs::path details = FileOf(folder, name, kDetails), fresh = details.string() + std::string(kFresh);
  if (!fs::exists(details, error) && ReadDetails(fresh)) fs::rename(fresh, details, error);
}

std::vector<std::string> NamesIn(const fs::path& folder, std::string_view ending) {
  std::vector<std::string> names;
  std::error_code error;
  for (fs::directory_iterator at(folder, error), end; !error && at != end; at.increment(error)) {
    std::string name = at->path().filename().string();
    if (!name.ends_with(ending)) continue;
    name.resize(name.size() - ending.size());
    if (IsName(name)) names.push_back(std::move(name));
  }
  return names;
}

void RemoveUnfinished(const fs::path& folder) {
  std::error_code error;
  for (const std::string_view ending : {kPicture, kDetails}) {
    const std::string unfinished = std::string(ending) + std::string(kFresh);
    for (const std::string& name : NamesIn(folder, unfinished)) fs::remove(FileOf(folder, name, unfinished), error);
  }
}

std::tm LocalTime(int64_t seconds) {
  const std::time_t time = static_cast<std::time_t>(seconds);
  std::tm local{};
#if defined(_WIN32)
  localtime_s(&local, &time);
#else
  localtime_r(&time, &local);
#endif
  return local;
}

std::string FreeName(const fs::path& folder, int64_t taken) {
  const std::tm local = LocalTime(taken);
  char text[kLongestName];
  std::strftime(text, sizeof(text), "%Y-%m-%d_%H-%M-%S", &local);
  std::string name = text;
  std::error_code error;
  for (int copy = 2; fs::exists(FileOf(folder, name, kPicture), error); ++copy) name = text + ("_" + std::to_string(copy));
  return name;
}

}  // namespace

int64_t LocalSeconds(int64_t seconds) {
  using namespace std::chrono;
  const std::tm local = LocalTime(seconds);
  const sys_days day = year{local.tm_year + 1900} / (local.tm_mon + 1) / local.tm_mday;
  return duration_cast<std::chrono::seconds>(day.time_since_epoch() + hours{local.tm_hour} + minutes{local.tm_min}).count() +
         local.tm_sec;
}

bool IsPhotoJpeg(std::span<const uint8_t> jpeg) {
  return jpeg.size() <= kLargestJpeg && StartsAsPhoto(jpeg) && EndsAsJpeg(jpeg);
}

std::span<const uint8_t> JpegIn(std::span<const uint8_t> buffer) {
  size_t at = 2;
  while (at + 3 < buffer.size() && buffer[at] == 0xFF && buffer[at + 1] != 0xDA)
    at += 2 + (size_t(buffer[at + 2]) << 8 | buffer[at + 3]);
  while (at + 1 < buffer.size() && !(buffer[at] == 0xFF && buffer[at + 1] == 0xD9)) ++at;
  return at + 1 < buffer.size() ? buffer.first(at + 2) : std::span<const uint8_t>();
}

bool ParseDetails(std::string_view text, Details& details) {
  const Json all = Json::parse(text, nullptr, false);
  if (!all.is_object()) return false;
  const auto title = all.find("title"), description = all.find("description"), taken = all.find("taken"),
             data = all.find("data");
  if (title == all.end() || !title->is_string() || description == all.end() || !description->is_string() ||
      taken == all.end() || !taken->is_number_integer() || data == all.end() || !data->is_object())
    return false;
  details = {ShownText(title->get<std::string>()), ShownText(description->get<std::string>()), data->dump(),
             taken->get<int64_t>()};
  return details.data.size() <= kLongestData;
}

std::vector<Photo> ListPhotos(const fs::path& folder) {
  const std::vector<std::string> names = NamesIn(folder, kPicture);
  for (const std::string& name : names) FinishChange(folder, name);
  RemoveUnfinished(folder);

  std::vector<Photo> photos;
  for (const std::string& name : names) {
    if (!LooksLikePhoto(FileOf(folder, name, kPicture))) continue;
    if (std::optional<Details> details = ReadDetails(FileOf(folder, name, kDetails)))
      photos.push_back({name, std::move(*details)});
  }
  std::ranges::sort(photos, [](const Photo& a, const Photo& b) {
    return a.details.taken != b.details.taken ? a.details.taken > b.details.taken : a.name > b.name;
  });
  if (photos.size() > kMostPhotos) photos.resize(kMostPhotos);
  return photos;
}

std::vector<uint8_t> ReadPhoto(const fs::path& folder, const std::string& name) {
  std::vector<uint8_t> jpeg = ReadBytes(FileOf(folder, name, kPicture), kLargestJpeg);
  if (!IsPhotoJpeg(jpeg)) jpeg.clear();
  return jpeg;
}

Result WritePhoto(const fs::path& folder, const Details& details, std::span<const uint8_t> buffer) {
  const std::span<const uint8_t> jpeg = JpegIn(buffer);
  const std::string text = TextOf(details);
  if (!IsPhotoJpeg(jpeg) || text.empty()) return Result::kFailed;
  std::error_code error;
  fs::create_directories(folder, error);
  if (!fs::is_directory(folder, error)) return Result::kFailed;
  if (ListPhotos(folder).size() >= kMostPhotos) return Result::kFull;
  if (!HasRoom(folder, jpeg.size() + text.size())) return Result::kNoRoom;

  const std::string name = FreeName(folder, details.taken);
  const fs::path picture = FileOf(folder, name, kPicture), about = FileOf(folder, name, kDetails);
  const fs::path fresh_picture = picture.string() + std::string(kFresh), fresh_about = about.string() + std::string(kFresh);
  if (WriteBytes(fresh_picture, jpeg.data(), jpeg.size()) && WriteBytes(fresh_about, text.data(), text.size())) {
    fs::rename(fresh_picture, picture, error);
    if (!error) fs::rename(fresh_about, about, error);
    if (!error) return Result::kDone;
  }
  std::error_code ignored;
  for (const fs::path& left : {fresh_picture, fresh_about, picture}) fs::remove(left, ignored);
  return HasRoom(folder, jpeg.size() + text.size()) ? Result::kFailed : Result::kNoRoom;
}

Result ChangeDetails(const fs::path& folder, const std::string& name, const Details& details) {
  const fs::path about = FileOf(folder, name, kDetails), fresh = about.string() + std::string(kFresh);
  const std::optional<Details> old = ReadDetails(about);
  if (!old) return Result::kFailed;
  const std::string text = TextOf({details.title, details.description, details.data, old->taken});
  std::error_code error;
  if (text.empty() || !WriteBytes(fresh, text.data(), text.size())) {
    fs::remove(fresh, error);
    return HasRoom(folder, text.size()) ? Result::kFailed : Result::kNoRoom;
  }
  fs::remove(about, error);
  fs::rename(fresh, about, error);
  return error ? Result::kFailed : Result::kDone;
}

Result RemovePhoto(const fs::path& folder, const std::string& name) {
  std::error_code about_error, picture_error;
  fs::remove(FileOf(folder, name, kDetails), about_error);
  fs::remove(FileOf(folder, name, kPicture), picture_error);
  return about_error || picture_error ? Result::kFailed : Result::kDone;
}

}  // namespace gtav::photos
