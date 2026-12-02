#include "game_menu.h"

#include "menu_xml.h"
#include "rpf.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <array>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string_view>

REXCVAR_DEFINE_BOOL(gtav_game_menu, true, "GTAV",
                    "Pause menu: the language row and the port's Graphics settings (read when the game starts)");

namespace gtav::menu {

namespace {

constexpr uint32_t kMenuPath = 0x820096E4;
constexpr uint32_t kMenuPathPage = 0x82009000;
constexpr std::string_view kOriginalPath = "common:/data/ui/pausemenu.xml";
constexpr std::string_view kPatchedPath = "game:/gtav_nx/pausemenu.xml";
constexpr uint32_t kRpfKey = 0x83D2FEF8;
constexpr uint32_t kPreferences = 0x839F6138;
constexpr int kPrefLanguage = 28;
constexpr int kLanguageRussian = 7;

constexpr uint32_t Joaat(std::string_view text) {
  uint32_t h = 0;
  for (char c : text) {
    h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

struct Label {
  uint32_t hash;
  const char* english;
  const char* russian;
};

constexpr Label MakeLabel(std::string_view name, const char* english, const char* russian) {
  return {Joaat(name), english, russian};
}

constexpr std::array<Label, 17> kLabels = {{
    MakeLabel("GTAVNX_PANE_GFX", "Graphics", "Графика"),
    MakeLabel("GTAVNX_RES", "Scene resolution *", "Разрешение сцены *"),
    MakeLabel("GTAVNX_MSAA", "MSAA 2x *", "MSAA 2x *"),
    MakeLabel("GTAVNX_FSR", "Sharpening (FSR)", "Резкость (FSR)"),
    MakeLabel("GTAVNX_POP", "Population density", "Плотность населения"),
    MakeLabel("GTAVNX_LOD", "Distance scaling", "Масштаб дальности"),
    MakeLabel("GTAVNX_SHADOW", "Shadow distance", "Дальность теней"),
    MakeLabel("GTAVNX_LAMPS", "Lamp shadows", "Тени от фонарей"),
    MakeLabel("GTAVNX_REFL", "Reflections", "Отражения"),
    MakeLabel("GTAVNX_GRASS", "Grass *", "Трава *"),
    MakeLabel("GTAVNX_PROC", "Small objects *", "Мелкие объекты *"),
    MakeLabel("GTAVNX_CARS", "Distant cars *", "Дальние машины *"),
    MakeLabel("GTAVNX_RES_0", "640x360", "640x360"),
    MakeLabel("GTAVNX_RES_1", "768x432", "768x432"),
    MakeLabel("GTAVNX_RES_2", "896x504", "896x504"),
    MakeLabel("GTAVNX_RES_3", "1024x576", "1024x576"),
    MakeLabel("GTAVNX_RES_4", "1280x720", "1280x720"),
}};

std::filesystem::path g_game_root;
std::filesystem::path g_update_root;
std::mutex g_labels_mutex;
std::array<std::array<uint32_t, 2>, kLabels.size()> g_label_guest{};

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

uint32_t GuestLabel(uint8_t* base, size_t index) {
  const int language = Be32(base + kPreferences + 4 * kPrefLanguage) == kLanguageRussian ? 1 : 0;
  std::lock_guard lock(g_labels_mutex);
  uint32_t& at = g_label_guest[index][size_t(language)];
  if (!at) {
    const char* text = language ? kLabels[index].russian : kLabels[index].english;
    const size_t size = std::strlen(text) + 1;
    auto* memory = REX_KERNEL_MEMORY();
    at = memory->SystemHeapAlloc(uint32_t(size));
    std::memcpy(memory->TranslateVirtual<uint8_t*>(at), text, size);
  }
  return at;
}

void Install(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  auto* memory = REX_KERNEL_MEMORY();
  char* path = memory->TranslateVirtual<char*>(kMenuPath);
  if (std::string_view(path, kOriginalPath.size() + 1) != std::string_view(kOriginalPath.data(), kOriginalPath.size() + 1)) {
    REXLOG_WARN("[menu] not the TU27 image: the game's pause menu is left as it is");
    return;
  }
  std::array<uint8_t, 32> key;
  std::memcpy(key.data(), memory->TranslateVirtual<uint8_t*>(kRpfKey), key.size());
  std::string_view source = "update.rpf";
  std::optional<std::string> xml = ReadRpfFile(update_root / "update.rpf", "pausemenu.xml", key);
  if (!xml) {
    source = "common.rpf";
    xml = ReadRpfFile(game_root / "common.rpf", "pausemenu.xml", key);
  }
  if (!xml) {
    REXLOG_WARN("[menu] pausemenu.xml not found in update.rpf or common.rpf: the game's pause menu is left as it is");
    return;
  }
  const std::optional<std::string> patched = PatchPauseMenu(*xml);
  if (!patched) {
    REXLOG_WARN("[menu] pausemenu.xml from {} is not the expected one: the game's pause menu is left as it is", source);
    return;
  }
  const auto file = game_root / "gtav_nx" / "pausemenu.xml";
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  std::ofstream out(file, std::ios::binary);
  if (!out.write(patched->data(), std::streamsize(patched->size()))) {
    REXLOG_WARN("[menu] cannot write {}: the game's pause menu is left as it is", file.string());
    return;
  }
  out.close();
  auto* heap = memory->LookupHeap(kMenuPath);
  uint32_t old = 0;
  heap->Protect(kMenuPathPage, 0x1000, rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, &old);
  std::memset(path, 0, kOriginalPath.size() + 1);
  std::memcpy(path, kPatchedPath.data(), kPatchedPath.size());
  heap->Protect(kMenuPathPage, 0x1000, old);
  REXLOG_INFO("[menu] pausemenu.xml from {} ({} bytes) with the language row and the Graphics screen", source,
              patched->size());
}

}  // namespace

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  g_game_root = game_root;
  g_update_root = update_root;
}

}  // namespace gtav::menu

REX_EXTERN(__imp__sub_822C29A0);
REX_HOOK_RAW(sub_822C29A0) {
  static std::once_flag once;
  if (REXCVAR_GET(gtav_game_menu))
    std::call_once(once, [] { gtav::menu::Install(gtav::menu::g_game_root, gtav::menu::g_update_root); });
  __imp__sub_822C29A0(ctx, base);
}

REX_EXTERN(__imp__sub_82EE1CA8);
REX_HOOK_RAW(sub_82EE1CA8) {
  const uint32_t hash = ctx.r4.u32;
  for (size_t i = 0; i < gtav::menu::kLabels.size(); ++i) {
    if (gtav::menu::kLabels[i].hash != hash) continue;
    ctx.r3.u64 = gtav::menu::GuestLabel(base, i);
    return;
  }
  __imp__sub_82EE1CA8(ctx, base);
}
