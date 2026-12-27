#include "online_same_game.h"

#include "../gtav_guest.h"

#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <cstdint>
#include <optional>

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kGameFiles = At(0x1977724), kSumGameFiles = At(0x0FB0088);
constexpr uint32_t kScriptPlaces = 28;

constexpr uint32_t kScripts = At(0x1B6D664), kStreamed = At(0x1DE00F4), kArchives = At(0x1D58840);
constexpr uint32_t kFirstStreamed = 4, kNames = 96, kNameChains = 100, kNameChainCount = 104;
constexpr uint32_t kStreamedBytes = 8, kNameBytes = 8, kNameSlot = 4, kNextName = 6, kLastName = 0xFFFF;
constexpr uint32_t kEntries = 16, kEntryBytes = 16, kMemorySizes = 8, kVideoSizes = 12;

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
  rex::system::kernel_state()->function_dispatcher()->GetFunction(kSumGameFiles)(ctx, base);
  ctx = saved;
}

}  // namespace

namespace gtav::online {

void KeepSameGame(PPCContext& ctx, uint8_t* base) {
  static std::optional<uint32_t> kept;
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

}  // namespace gtav::online
