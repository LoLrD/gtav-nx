#include "game_menu.h"

#include "menu_xml.h"
#include "native/menu.h"
#include "rpf.h"
#include "shader_harvest.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/func.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/user_profile.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>

REXCVAR_DEFINE_BOOL(gtav_game_menu, true, "GTAV",
                    "Pause menu: the language row and the port's Graphics settings (read when the game starts)");
REXCVAR_DEFINE_INT32(gtav_look, 0, "GTAV",
                     "Look of the game, applied when it starts: 1 = Speed (854x480, half the population, no reverb), "
                     "2 = Graphics (1280x720, the game's own population and reverb), 0 = the settings as given");
REXCVAR_DECLARE(double, gtav_native_render_scale);
REXCVAR_DECLARE(bool, gtav_native_msaa_2x);
REXCVAR_DECLARE(double, gtav_native_fsr_sharpness);
REXCVAR_DECLARE(double, gtav_density);
REXCVAR_DECLARE(int32_t, gtav_pop_budget);
REXCVAR_DECLARE(double, gtav_pop_range);
REXCVAR_DECLARE(bool, gtav_ambient_traffic);
REXCVAR_DECLARE(double, gtav_lod_scale);
REXCVAR_DECLARE(double, gtav_shadow_scale);
REXCVAR_DECLARE(bool, gtav_light_shadows);
REXCVAR_DECLARE(bool, gtav_light_shadow_draws);
REXCVAR_DECLARE(bool, gtav_reflection_draws);
REXCVAR_DECLARE(bool, gtav_grass);
REXCVAR_DECLARE(bool, gtav_procobj);
REXCVAR_DECLARE(bool, gtav_distant_cars);
REXCVAR_DECLARE(bool, gtav_audio_reverb);
REXCVAR_DECLARE(bool, gtav_audio_kill_reverb_buses);
REXCVAR_DECLARE(uint32_t, user_language);
#if defined(__SWITCH__)
REXCVAR_DECLARE(int32_t, input_gyro);
REXCVAR_DECLARE(double, input_gyro_sensitivity);
#endif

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
constexpr uint32_t kPauseFlags[] = {0x839F64F1, 0x839F64DB};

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

constexpr uint32_t kRestoreGraphics = Joaat("RESTORE_DEFAULTS_GTAVNX_GRAPHICS");
constexpr uint32_t kRestoreControls = Joaat("RESTORE_DEFAULTS_CONTROLS");
#if defined(__SWITCH__)
constexpr bool kGyroRows = true;
#else
constexpr bool kGyroRows = false;
#endif

struct Label {
  uint32_t hash;
  const char* english;
  const char* russian;
};

constexpr Label MakeLabel(std::string_view name, const char* english, const char* russian) {
  return {Joaat(name), english, russian};
}

constexpr std::array<Label, 19> kLabels = {{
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
    MakeLabel("GTAVNX_GYRO", "Gyro aiming", "Прицеливание гироскопом"),
    MakeLabel("GTAVNX_GYRO_SENS", "Gyro sensitivity", "Чувствительность гироскопа"),
    MakeLabel("GTAVNX_RES_0", "640x360", "640x360"),
    MakeLabel("GTAVNX_RES_1", "768x432", "768x432"),
    MakeLabel("GTAVNX_RES_2", "896x504", "896x504"),
    MakeLabel("GTAVNX_RES_3", "1024x576", "1024x576"),
    MakeLabel("GTAVNX_RES_4", "1280x720", "1280x720"),
}};

std::filesystem::path g_game_root;
std::atomic<bool> g_installed{false};
std::mutex g_sync_mutex;
RowValues g_shown{};
std::filesystem::path g_update_root;
std::mutex g_labels_mutex;
std::array<std::array<uint32_t, 2>, kLabels.size()> g_label_guest{};

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void StoreBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

Cvars ReadCvars() {
  Cvars c;
  c.render_scale = REXCVAR_GET(gtav_native_render_scale);
  c.fsr_sharpness = REXCVAR_GET(gtav_native_fsr_sharpness);
  c.density = REXCVAR_GET(gtav_density);
  c.pop_range = REXCVAR_GET(gtav_pop_range);
  c.lod_scale = REXCVAR_GET(gtav_lod_scale);
  c.shadow_scale = REXCVAR_GET(gtav_shadow_scale);
  c.pop_budget = REXCVAR_GET(gtav_pop_budget);
  c.msaa = REXCVAR_GET(gtav_native_msaa_2x);
  c.ambient_traffic = REXCVAR_GET(gtav_ambient_traffic);
  c.light_shadows = REXCVAR_GET(gtav_light_shadows) && REXCVAR_GET(gtav_light_shadow_draws);
  c.reflections = REXCVAR_GET(gtav_reflection_draws);
  c.grass = REXCVAR_GET(gtav_grass);
  c.procobj = REXCVAR_GET(gtav_procobj);
  c.distant_cars = REXCVAR_GET(gtav_distant_cars);
#if defined(__SWITCH__)
  c.gyro_mode = REXCVAR_GET(input_gyro);
  c.gyro_sensitivity = REXCVAR_GET(input_gyro_sensitivity);
#else
  c.gyro_mode = 0;
  c.gyro_sensitivity = 1.0;
#endif
  return c;
}

void WriteCvars(const Cvars& c) {
  REXCVAR_SET(gtav_native_render_scale, c.render_scale);
  REXCVAR_SET(gtav_native_fsr_sharpness, c.fsr_sharpness);
  REXCVAR_SET(gtav_density, c.density);
  REXCVAR_SET(gtav_pop_range, c.pop_range);
  REXCVAR_SET(gtav_lod_scale, c.lod_scale);
  REXCVAR_SET(gtav_shadow_scale, c.shadow_scale);
  REXCVAR_SET(gtav_pop_budget, c.pop_budget);
  REXCVAR_SET(gtav_native_msaa_2x, c.msaa);
  REXCVAR_SET(gtav_ambient_traffic, c.ambient_traffic);
  REXCVAR_SET(gtav_light_shadows, c.light_shadows);
  REXCVAR_SET(gtav_light_shadow_draws, c.light_shadows);
  REXCVAR_SET(gtav_reflection_draws, c.reflections);
  REXCVAR_SET(gtav_grass, c.grass);
  REXCVAR_SET(gtav_procobj, c.procobj);
  REXCVAR_SET(gtav_distant_cars, c.distant_cars);
#if defined(__SWITCH__)
  REXCVAR_SET(input_gyro, c.gyro_mode);
  REXCVAR_SET(input_gyro_sensitivity, c.gyro_sensitivity);
#endif
}

#if defined(__SWITCH__)
constexpr Cvars kPortDefaults = {0.5, 0.25, 0.5, 0.8, 0.0, 1.0, 1, false, false, false, false, false, false, false, 1, 1.0};

void ResetGraphicsCvars() {
  Cvars defaults = kPortDefaults;
  const Cvars now = ReadCvars();
  defaults.gyro_mode = now.gyro_mode;
  defaults.gyro_sensitivity = now.gyro_sensitivity;
  WriteCvars(defaults);
}
#else
constexpr std::array<std::string_view, 15> kGraphicsCvars = {
    "gtav_native_render_scale", "gtav_native_fsr_sharpness", "gtav_density",       "gtav_pop_range",
    "gtav_lod_scale",           "gtav_shadow_scale",         "gtav_pop_budget",    "gtav_native_msaa_2x",
    "gtav_ambient_traffic",     "gtav_light_shadows",        "gtav_light_shadow_draws",
    "gtav_reflection_draws",    "gtav_grass",                "gtav_procobj",       "gtav_distant_cars",
};

void ResetGraphicsCvars() {
  for (const std::string_view name : kGraphicsCvars) rex::cvar::ResetToDefault(name);
}
#endif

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

std::array<uint8_t, 32> ArchiveKey() {
  std::array<uint8_t, 32> key;
  std::memcpy(key.data(), REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(kRpfKey), key.size());
  return key;
}

void Install(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  auto* memory = REX_KERNEL_MEMORY();
  char* path = memory->TranslateVirtual<char*>(kMenuPath);
  if (std::string_view(path, kOriginalPath.size() + 1) != std::string_view(kOriginalPath.data(), kOriginalPath.size() + 1)) {
    REXLOG_WARN("[menu] not the TU27 image: the game's pause menu is left as it is");
    return;
  }
  const std::array<uint8_t, 32> key = ArchiveKey();
  const auto archive = PauseMenuArchive(game_root, update_root);
  const std::string source = archive.filename().string();
  const std::optional<std::string> xml = ReadRpfFile(archive, "pausemenu.xml", key);
  if (!xml) {
    REXLOG_WARN("[menu] pausemenu.xml not read from {}: the game's pause menu is left as it is", source);
    return;
  }
  const std::optional<std::string> patched = PatchPauseMenu(*xml, kGyroRows);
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
  g_installed = true;
  REXLOG_INFO("[menu] pausemenu.xml from {} ({} bytes) with the language row and the Graphics screen", source,
              patched->size());
}

}  // namespace

void ShowRows(uint8_t* prefs, const Cvars& cvars) {
  for (size_t row = 0; row < kMenuRows.size(); ++row) {
    g_shown[row] = ToPref(int(row), cvars);
    StoreBe32(prefs + 4 * kMenuRows[row].pref_index, uint32_t(g_shown[row]));
  }
}

void RestoreGraphicsDefaults(uint8_t* base) {
  std::lock_guard lock(g_sync_mutex);
  ResetGraphicsCvars();
  ShowRows(base + kPreferences, ReadCvars());
  gtav::native::menu::SaveSettings();
  REXLOG_INFO("[menu] Graphics restored to the defaults");
}

void RestoreGyroDefaults(uint8_t* base) {
  std::lock_guard lock(g_sync_mutex);
  rex::cvar::ResetToDefault("input_gyro");
  rex::cvar::ResetToDefault("input_gyro_sensitivity");
  ShowRows(base + kPreferences, ReadCvars());
  gtav::native::menu::SaveSettings();
  REXLOG_INFO("[menu] gyro restored to the defaults");
}

void SyncPreferences(uint8_t* base) {
  if (!g_installed.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_sync_mutex);
  uint8_t* prefs = base + kPreferences;
  Cvars cvars = ReadCvars();
  if (base[kPauseFlags[0]] || base[kPauseFlags[1]]) {
    RowValues now;
    for (size_t row = 0; row < now.size(); ++row) now[row] = int(Be32(prefs + 4 * kMenuRows[row].pref_index));
    const int changed = ChangedRow(g_shown, now);
    if (changed < 0 && now == g_shown) return;
    if (changed < 0) {
      REXLOG_INFO("[menu] the game rewrote several Graphics rows at once: the port settings are kept");
    } else {
      FromPref(changed, now[size_t(changed)], cvars);
      WriteCvars(cvars);
      gtav::native::menu::SaveSettings();
      REXLOG_INFO("[menu] {} = {}", kMenuRows[size_t(changed)].label, now[size_t(changed)]);
    }
  }
  ShowRows(prefs, cvars);
}

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  g_game_root = game_root;
  g_update_root = update_root;
}

void HarvestShadersWhenReady(const std::filesystem::path& out_dir) {
  std::thread([out_dir] {
    std::array<uint8_t, 32> key = ArchiveKey();
    while (std::all_of(key.begin(), key.end(), [](uint8_t b) { return b == 0; })) {
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      key = ArchiveKey();
    }
    shader_harvest::Harvest(g_game_root, g_update_root, key, out_dir);
    rex::FlushLogging();
    std::_Exit(0);
  }).detach();
}

void ApplyLook() {
  const int look = REXCVAR_GET(gtav_look);
  if (look != kLookSpeed && look != kLookGraphics) return;
  const Look& preset = look == kLookGraphics ? kGraphicsLook : kSpeedLook;
  REXCVAR_SET(gtav_native_render_scale, preset.render_scale);
  REXCVAR_SET(gtav_density, preset.density);
  REXCVAR_SET(gtav_pop_range, preset.pop_range);
  REXCVAR_SET(gtav_pop_budget, preset.pop_budget);
  REXCVAR_SET(gtav_ambient_traffic, preset.ambient_traffic);
  REXCVAR_SET(gtav_audio_reverb, preset.reverb);
  REXCVAR_SET(gtav_audio_kill_reverb_buses, !preset.reverb);
  REXLOG_INFO("[menu] look {}: render scale {:.4f}, population density {:.1f}, reverb {}",
              look == kLookGraphics ? "Graphics" : "Speed", preset.render_scale, preset.density,
              preset.reverb ? "on" : "off");
}

void ApplySavedLanguage() {
  if (!REXCVAR_GET(gtav_game_menu) || REXCVAR_GET(user_language)) return;
  constexpr uint32_t kTitleSettings = 0x63E83FFF;
  using rex::system::xam::UserProfile;
  const auto* settings = static_cast<UserProfile::BinarySetting*>(
      REX_KERNEL_STATE()->user_profile()->GetSetting(kTitleSettings));
  const std::optional<uint32_t> language = ProfileLanguage(settings->value);
  if (!language) {
    REXLOG_INFO("[menu] no language in the saved profile: the game starts in the console's language");
    return;
  }
  REXCVAR_SET(user_language, *language);
  REXLOG_INFO("[menu] the game starts in the language of the saved profile ({})", *language);
}

}  // namespace gtav::menu

REX_EXTERN(__imp__sub_822C29A0);
REX_HOOK_RAW(sub_822C29A0) {
  static std::once_flag once;
  if (REXCVAR_GET(gtav_game_menu))
    std::call_once(once, [] { gtav::menu::Install(gtav::menu::g_game_root, gtav::menu::g_update_root); });
  __imp__sub_822C29A0(ctx, base);
}

REX_EXTERN(__imp__sub_822CD8D8);
REX_HOOK_RAW(sub_822CD8D8) {
  const uint32_t action = ctx.r5.u32;
  __imp__sub_822CD8D8(ctx, base);
  if (!gtav::menu::g_installed.load(std::memory_order_acquire)) return;
  if (action == gtav::menu::kRestoreGraphics) gtav::menu::RestoreGraphicsDefaults(base);
  if (gtav::menu::kGyroRows && action == gtav::menu::kRestoreControls) gtav::menu::RestoreGyroDefaults(base);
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
