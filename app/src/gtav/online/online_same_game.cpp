#include "online_same_game.h"

#include "../gtav_guest.h"
#include "online_peer.h"

#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <fmt/format.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace {

using namespace gtav::guest;
using gtav::online::GameFiles;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kGameFiles = At(0x1977724), kSumGameFiles = At(0x0FB0088);
constexpr uint32_t kScriptPlaces = 28;

constexpr uint32_t kScripts = At(0x1B6D664), kStreamed = At(0x1DE00F4), kArchives = At(0x1D58840);
constexpr uint32_t kFirstStreamed = 4, kNames = 96, kNameChains = 100, kNameChainCount = 104;
constexpr uint32_t kStreamedBytes = 8, kNameBytes = 8, kNameSlot = 4, kNextName = 6, kLastName = 0xFFFF;
constexpr uint32_t kEntries = 16, kEntryBytes = 16, kMemorySizes = 8, kVideoSizes = 12;

struct Compared {
  std::string_view name;
  uint32_t at;
  bool byte = false;
};
constexpr std::array<Compared, std::tuple_size_v<GameFiles>> kCompared = {
    {{"data files", 0}, {"their count", 4}, {"interiors", 8}, {"count of interiors", 12}, {"tunables", 16}, {"mark", 20, true},
     {"size of the update's scripts", 24}, {"scripts", kScriptPlaces}, {"guard", 36}}};

struct Sizes {
  uint32_t memory = 0, video = 0;
};

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }
uint32_t Half(uint8_t* base, uint32_t at) { return Get16(Host(base, at)); }

uint32_t Mixed(uint32_t sum, uint32_t value) {
  sum += value;
  sum += sum << 10;
  sum ^= sum >> 6;
  sum += sum << 3;
  sum ^= sum >> 11;
  return sum + (sum << 15);
}

std::optional<Sizes> Unpacked(uint8_t* base, uint32_t file) {
  const uint32_t archive = Word(base, kArchives + (file >> 16) * 4);
  const uint32_t entries = archive ? Word(base, archive + kEntries) : 0;
  if (!entries) return std::nullopt;
  const uint32_t entry = entries + (file & 0xFFFF) * kEntryBytes;
  return Sizes{Word(base, entry + kMemorySizes), Word(base, entry + kVideoSizes)};
}

std::optional<uint32_t> ScriptsNumber(uint8_t* base) {
  const uint32_t streamed = Word(base, kStreamed) + Word(base, kScripts + kFirstStreamed) * kStreamedBytes;
  const uint32_t names = Word(base, kScripts + kNames), chains = Word(base, kScripts + kNameChains);
  uint32_t number = 0;
  for (uint32_t chain = 0; chain < Half(base, kScripts + kNameChainCount); ++chain) {
    for (uint32_t i = Half(base, chains + chain * 2); i != kLastName; i = Half(base, names + i * kNameBytes + kNextName)) {
      const uint32_t name = names + i * kNameBytes;
      const auto sizes = Unpacked(base, Word(base, streamed + Half(base, name + kNameSlot) * kStreamedBytes));
      if (!sizes) return std::nullopt;
      number += Mixed(Mixed(Mixed(0, Word(base, name)), sizes->memory), sizes->video);
    }
  }
  return number;
}

void SumGameFiles(PPCContext& ctx, uint8_t* base, uint32_t files) {
  const PPCContext saved = ctx;
  ctx.r1.u32 = (saved.r1.u32 - 512) & ~15u;
  ctx.r3.u64 = files;
  rex::ppc::CallGuest(rex::system::kernel_state()->function_dispatcher()->GetFunction(kSumGameFiles), ctx, base);
  ctx = saved;
}

std::optional<uint32_t> kept;

GameFiles FilesAt(uint8_t* base, uint32_t at) {
  GameFiles files;
  for (size_t i = 0; i < files.size(); ++i)
    files[i] = kCompared[i].byte ? *Host(base, at + kCompared[i].at) : Word(base, at + kCompared[i].at);
  return files;
}

std::string Shown(const GameFiles& files) {
  std::string shown;
  for (size_t i = 0; i < files.size(); ++i) shown += fmt::format("{}{} {:X}", i ? ", " : "", kCompared[i].name, files[i]);
  return shown;
}

std::string Differences(const GameFiles& mine, const GameFiles& theirs) {
  std::string names;
  for (size_t i = 0; i < mine.size(); ++i)
    if (mine[i] != theirs[i]) names += fmt::format("{}{}", names.empty() ? "" : ", ", kCompared[i].name);
  return names.empty() ? "nothing" : names;
}

}  // namespace

namespace gtav::online {

void KeepSameGame(PPCContext& ctx, uint8_t* base) {
  const uint32_t files = Word(base, kGameFiles), places = Word(base, files + kScriptPlaces);
  if (places == kept) return;
  const auto number = ScriptsNumber(base);
  if (!number) return;
  kept = number;
  Put(Host(base, files + kScriptPlaces), *number);
  Mark(base, files + kScriptPlaces, 4);
  SumGameFiles(ctx, base, files);
  REXLOG_INFO("[online] the scripts' number: {:08X} by their places in the archives, {:08X} by their names and sizes", places, *number);
}

void CompareGames(uint8_t* base) {
  static GameFiles mine_shown{};
  static std::map<uint64_t, GameFiles> theirs_shown;
  const GameFiles mine = FilesAt(base, Word(base, kGameFiles));
  if (Word(base, Word(base, kGameFiles) + kScriptPlaces) != kept) return;
  ShareFiles(mine);
  const bool changed = mine != mine_shown;
  if (changed) REXLOG_INFO("[online] this game's files: {}", Shown(mine));
  mine_shown = mine;
  for (const Player& player : Players()) {
    GameFiles& shown = theirs_shown[player.xuid];
    if (player.files == GameFiles{} || (!changed && player.files == shown)) continue;
    if (player.files != shown) REXLOG_INFO("[online] the files of {}: {}", player.name, Shown(player.files));
    REXLOG_INFO("[online] different in this game and in the game of {}: {}", player.name, Differences(mine, player.files));
    shown = player.files;
  }
}

}  // namespace gtav::online
