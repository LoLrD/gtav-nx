#include "online_copies.h"

#include "online_files.h"

#include <rex/logging.h>

#include <fmt/format.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iterator>
#include <system_error>

namespace {

namespace fs = std::filesystem;

constexpr size_t kCopiesKept = 3, kNumberLength = 4, kNameLength = kNumberLength + sizeof(" 2026-12-28") - 1;
constexpr const char* kStats = "server_stats.bin";

bool Empty(const fs::path& path) {
  std::error_code error;
  const fs::path file = gtav::online::Latest(path);
  return !fs::exists(file, error) || fs::file_size(file, error) == 0;
}

bool IsCopy(const fs::path& folder) {
  const std::string name = folder.filename().string();
  return name.size() == kNameLength && name[kNumberLength] == ' ' &&
         std::all_of(name.begin(), name.begin() + kNumberLength, [](unsigned char c) { return std::isdigit(c); });
}

std::vector<fs::path> FilesIn(const fs::path& folder) {
  std::error_code error;
  std::vector<fs::path> files;
  for (const auto& entry : fs::directory_iterator(folder, error)) files.push_back(entry.path());
  std::ranges::sort(files);
  return files;
}

std::vector<fs::path> Copies(const fs::path& online) {
  std::vector<fs::path> copies = FilesIn(online / "copies");
  std::erase_if(copies, [](const fs::path& folder) { return !IsCopy(folder); });
  return copies;
}

bool Whole(const fs::path& copy) { return !Empty(copy / kStats); }

std::string DateOf(const fs::path& copy) { return copy.filename().string().substr(kNumberLength + 1); }

void DropOldCopies(const fs::path& online) {
  std::vector<fs::path> copies = Copies(online);
  const auto whole = std::ranges::stable_partition(copies, [](const fs::path& copy) { return !Whole(copy); });
  copies.resize(copies.size() - std::min(whole.size(), kCopiesKept));
  std::error_code error;
  for (const fs::path& copy : copies) fs::remove_all(copy, error);
}

}  // namespace

namespace gtav::online {

fs::path CharacterFolder(const fs::path& online) { return online / "GTA5" / "saves" / "mpstats"; }

std::vector<char> ReadWhole(const fs::path& path) {
  std::ifstream file(Latest(path), std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

std::optional<std::string> BringCharacterBack(const fs::path& online) {
  std::vector<fs::path> copies = Copies(online);
  std::erase_if(copies, [](const fs::path& copy) { return !Whole(copy); });
  if (copies.empty()) return std::nullopt;
  const fs::path folder = CharacterFolder(online);
  std::vector<fs::path> files = FilesIn(copies.back());
  const auto lost = std::ranges::stable_partition(files, [&](const fs::path& file) { return !Empty(folder / file.filename()); });
  if (lost.empty()) return std::nullopt;
  for (const fs::path& file : files)
    if (!WriteWhole(folder / file.filename(), ReadWhole(file))) return std::nullopt;
  REXLOG_WARN("[online] {} of the character's files were lost: all {} are back from the copy {}", lost.size(), files.size(),
              copies.back().filename().string());
  return DateOf(copies.back());
}

void KeepCharacterCopy(const fs::path& online, const std::vector<SavedFile>& files, const std::string& today) {
  std::vector<fs::path> copies = Copies(online);
  if (!copies.empty() && Whole(copies.back()) && DateOf(copies.back()) == today) return;
  const int number = copies.empty() ? 1 : std::stoi(copies.back().filename().string()) + 1;
  const fs::path copy = online / "copies" / fmt::format("{:04} {}", number, today);
  for (const bool stats : {false, true})
    for (const SavedFile& file : files)
      if ((file.name == kStats) == stats && !WriteWhole(copy / file.name, file.data)) return;
  REXLOG_INFO("[online] the character's copy {}: {} files", copy.filename().string(), files.size());
  DropOldCopies(online);
}

}  // namespace gtav::online
