#include "gtav_data_check.h"

#include "gtav_quit.h"
#include "menu/rpf.h"

#include <crypto/TinySHA1.hpp>
#include <fmt/format.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system.h>
#include <rex/ui/windowed_app_context.h>

#include <array>
#include <fstream>
#include <optional>
#include <string_view>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_check_data, true, "GTAV",
                    "At start, check that the game's files are all there, that update.rpf is the one from Title Update 27 "
                    "and that no archive was copied in part; a problem is shown and the game closes");

namespace gtav {

namespace {

namespace fs = std::filesystem;

constexpr uint64_t kUpdateSize = 56389632;
constexpr std::array<uint8_t, 20> kUpdateSha1 = {0x9f, 0x96, 0x6d, 0x22, 0x14, 0x0f, 0xec, 0x10, 0x6b, 0xd2,
                                                 0xfc, 0xc6, 0x4d, 0xd6, 0x29, 0x69, 0xee, 0xbe, 0xc7, 0xc8};

std::string Missing(const fs::path& file) {
  return fmt::format("A game file is missing:\n{}\n\nCopy the game folder to the SD card again.", file.string());
}

std::vector<fs::path> Archives(const fs::path& game, const fs::path& user) {
  std::vector<fs::path> archives;
  for (const char* name : {"common.rpf", "xbox360a.rpf", "xbox360b.rpf", "audio_rel.rpf", "sfx/audio_cs.rpf",
                           "sfx/audio_misc.rpf", "sfx/audio_music.rpf", "sfx/audio_radio.rpf"})
    archives.push_back(game / name);
  const fs::path installed = user / "0000000000000000" / "545408A7" / "00000002";
  for (int i = 0; i < 4; ++i)
    archives.push_back(installed / fmt::format("545408A70000000{}", i) / fmt::format("part{}.rpf", i));
  return archives;
}

std::string ArchiveProblem(const fs::path& file) {
  std::error_code error;
  if (!fs::is_regular_file(file, error)) return Missing(file);
  char magic[4] = {};
  std::ifstream(file, std::ios::binary).read(magic, sizeof(magic));
  if (std::string_view(magic, sizeof(magic)) != "RPF7")
    return fmt::format("A game file is damaged:\n{}\n\nCopy it to the SD card again.", file.string());
  return {};
}

std::array<uint8_t, 20> Sha1(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  std::vector<char> block(1 << 20);
  sha1::SHA1 hash;
  while (in.read(block.data(), std::streamsize(block.size())) || in.gcount())
    hash.processBytes(block.data(), size_t(in.gcount()));
  std::array<uint8_t, 20> digest;
  hash.finalize(digest.data());
  return digest;
}

std::string UpdateProblem(const fs::path& file, const fs::path& cache) {
  std::error_code error;
  const uint64_t size = fs::file_size(file, error);
  if (error) return Missing(file);
  if (size != kUpdateSize)
    return fmt::format("This is not the update.rpf of Title Update 27:\n{}\n\nIt is {} bytes, the right one is {}. Take it "
                       "from Title Update 27 again.",
                       file.string(), size, kUpdateSize);
  const auto written = fs::last_write_time(file, error).time_since_epoch().count();
  const std::string mark = fmt::format("{} {}", size, error ? 0 : written);
  const fs::path checked = cache / "update_rpf_checked.txt";
  std::string line;
  if (!error && std::getline(std::ifstream(checked), line) && line == mark) return {};
  if (Sha1(file) != kUpdateSha1)
    return fmt::format("The game will not accept this file, it is changed or damaged:\n{}\n\nCopy update.rpf of Title "
                       "Update 27 to the SD card again, unchanged.",
                       file.string());
  fs::create_directories(cache, error);
  std::ofstream(checked) << mark << '\n';
  return {};
}

std::string CutGameArchive(const fs::path& game, const fs::path& user, std::span<const uint8_t, 32> archive_key) {
  for (const fs::path& archive : Archives(game, user)) {
    std::ifstream in(archive, std::ios::binary);
    const menu::RpfReader read = [&in](uint64_t offset, std::span<uint8_t> out) {
      in.clear();
      return bool(
          in.seekg(std::streamoff(offset)).read(reinterpret_cast<char*>(out.data()), std::streamsize(out.size())));
    };
    const std::optional<uint64_t> end = menu::RpfDataEnd(read, archive_key);
    const uint64_t size = fs::file_size(archive);
    if (!end || size < *end)
      return fmt::format("A game file is damaged or was not copied whole:\n{}\n\nCopy it to the SD card again.",
                         archive.string());
  }
  return {};
}

}  // namespace

std::string MissingGameData(const fs::path& game, const fs::path& update, const fs::path& user, const fs::path& cache) {
  if (!REXCVAR_GET(gtav_check_data)) return {};
  std::error_code error;
  if (!fs::is_regular_file(game / "default.xexp", error)) return Missing(game / "default.xexp");
  for (const fs::path& archive : Archives(game, user))
    if (std::string problem = ArchiveProblem(archive); !problem.empty()) return problem;
  return UpdateProblem(update / "update.rpf", cache);
}

void StopOnCutArchive(const fs::path& game, const fs::path& user, std::span<const uint8_t, 32> archive_key) {
  if (!REXCVAR_GET(gtav_check_data)) return;
  const std::string problem = CutGameArchive(game, user, archive_key);
  if (problem.empty()) return;
  REXLOG_ERROR("{}", problem);
  rex::ui::WindowedAppContext* app = rex::Runtime::instance()->app_context();
  app->CallInUIThread([problem] {
    rex::ShowSimpleMessageBox(rex::SimpleMessageBoxType::Error, problem);
    QuitNow();
  });
}

}  // namespace gtav
