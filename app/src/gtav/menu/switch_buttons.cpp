#include "switch_buttons.h"

#include "gfx_movie.h"
#include "read_patches.h"
#include "rpf.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/filesystem/read_filter.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#if REX_PLATFORM_SWITCH
constexpr bool kSwitchButtonsDefault = true;
#else
constexpr bool kSwitchButtonsDefault = false;
#endif

REXCVAR_DEFINE_BOOL(gtav_switch_buttons, kSwitchButtonsDefault, "GTAV",
                    "Switch button glyphs in the game's prompts and texts (read when the game starts)");
#if REX_PLATFORM_SWITCH
REXCVAR_DECLARE(bool, input_xbox_layout);
#endif

namespace gtav::menu {

namespace {

constexpr uint32_t kRpfKey = 0x83D2FEF8;
constexpr std::string_view kArchive = "xbox360a.rpf";
constexpr std::string_view kFontArchive = "data/cdimages/scaleform_platform_360.rpf";
constexpr std::string_view kFontMovie = "data/cdimages/scaleform_platform_360.rpf/font_lib_efigs_360.gfx";

enum class State { kPending, kReady, kOff };

std::mutex g_mutex;
State g_state = State::kPending;
std::vector<ReadPatch> g_patches;

bool IsArchive(const rex::filesystem::Entry& entry) {
  const std::string& name = entry.name();
  return std::equal(name.begin(), name.end(), kArchive.begin(), kArchive.end(),
                    [](char a, char b) { return std::tolower(static_cast<unsigned char>(a)) == b; });
}

std::optional<std::vector<ReadPatch>> BuildPatches(rex::filesystem::Entry& entry, std::span<const uint8_t, 32> key) {
  rex::filesystem::File* file = nullptr;
  if (XFAILED(entry.Open(rex::filesystem::FileAccess::kGenericRead, &file))) {
    REXLOG_WARN("[buttons] cannot open {}: the game's buttons are left as they are", entry.path());
    return {};
  }
  const RpfReader read = [file](uint64_t offset, std::span<uint8_t> out) {
    size_t done = 0;
    return XSUCCEEDED(file->ReadSync(out, size_t(offset), &done)) && done == out.size();
  };
  std::optional<std::vector<ReadPatch>> patches;
  const std::optional<RpfEntry> archive = FindRpfEntry(read, 0, kFontArchive, key);
  const std::optional<RpfEntry> movie = FindRpfEntry(read, 0, kFontMovie, key);
  const std::optional<std::vector<uint8_t>> original = movie ? ReadRpfEntry(read, *movie, key) : std::nullopt;
  file->Destroy();
  if (!archive || !original) {
    REXLOG_WARN("[buttons] font_lib_efigs_360.gfx not read from {}: the game's buttons are left as they are",
                entry.path());
    return {};
  }
#if REX_PLATFORM_SWITCH
  const bool by_position = REXCVAR_GET(input_xbox_layout);
#else
  const bool by_position = false;
#endif
  std::optional<std::vector<uint8_t>> restyled = SwitchButtonsMovie(*original, by_position);
  if (!restyled) {
    REXLOG_WARN("[buttons] font_lib_efigs_360.gfx is not the expected one: the game's buttons are left as they are");
    return {};
  }
  const size_t size = restyled->size();
  patches = RelocateRpfEntry(*archive, *movie, std::move(*restyled), entry.size(), key);
  if (patches->empty()) {
    REXLOG_WARN("[buttons] no room after {}: the game's buttons are left as they are", entry.path());
    return {};
  }
  REXLOG_INFO("[buttons] font_lib_efigs_360.gfx restyled for Switch ({} bytes, placed after {})", size, entry.name());
  return patches;
}

bool Ready(rex::filesystem::Entry& entry) {
  if (g_state == State::kPending) {
    std::array<uint8_t, 32> key;
    std::memcpy(key.data(), REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(kRpfKey), key.size());
    if (std::all_of(key.begin(), key.end(), [](uint8_t b) { return b == 0; })) {
      REXLOG_WARN("[buttons] the archive key is not ready at the first read of {}: the game's buttons are left as they are",
                  entry.name());
      g_state = State::kOff;
    } else if (std::optional<std::vector<ReadPatch>> patches = BuildPatches(entry, key)) {
      g_patches = std::move(*patches);
      g_state = State::kReady;
    } else {
      g_state = State::kOff;
    }
  }
  return g_state == State::kReady;
}

void Filter(rex::filesystem::Entry& entry, uint64_t offset, std::span<uint8_t> data) {
  if (!IsArchive(entry)) return;
  std::lock_guard lock(g_mutex);
  if (Ready(entry)) ApplyPatches(g_patches, offset, data);
}

size_t Extend(rex::filesystem::Entry& entry, uint64_t offset, std::span<uint8_t> buffer, size_t bytes_read) {
  if (!IsArchive(entry)) return 0;
  std::lock_guard lock(g_mutex);
  return Ready(entry) ? ExtendRead(g_patches, offset, buffer, bytes_read) : 0;
}

uint64_t ExtraSize(rex::filesystem::Entry& entry) {
  if (!IsArchive(entry)) return 0;
  std::lock_guard lock(g_mutex);
  return Ready(entry) ? PatchedSize(g_patches, entry.size()) - entry.size() : 0;
}

}  // namespace

void InstallSwitchButtons() {
  if (!REXCVAR_GET(gtav_switch_buttons)) return;
  rex::filesystem::SetReadFilter(Filter);
  rex::filesystem::SetReadExtension(Extend);
  rex::filesystem::SetSizeExtension(ExtraSize);
}

}  // namespace gtav::menu
