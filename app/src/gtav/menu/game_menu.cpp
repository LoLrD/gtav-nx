#include "game_menu.h"

#include "../gtav_data_check.h"
#include "../gtav_hud_scale.h"
#include "../gtav_ifruit.h"
#include "../gtav_script_call.h"
#include "../gtav_settings.h"
#include "../gtav_units.h"
#include "../gtav_words.h"
#include "menu_xml.h"
#include "rpf.h"
#include "switch_buttons.h"

#include "renut_engine/gpu/backend/lsfg_status.h"

#include <rex/cvar.h>
#include <rex/filesystem/vfs.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/ppc.h>
#include <rex/system/flags.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_game_menu, true, "GTAV",
                    "Pause menu: the language row, the port's Graphics screen and gyro rows, no online tabs (read "
                    "when the game starts)");
#if REX_PLATFORM_SWITCH
constexpr bool kSwitchAcceptCancelDefault = true;
#else
constexpr bool kSwitchAcceptCancelDefault = false;
#endif
REXCVAR_DEFINE_BOOL(gtav_switch_accept_cancel, kSwitchAcceptCancelDefault, "GTAV",
                    "When input_xbox_layout is true, swap frontend accept/cancel via standard_accept_cancel.meta so "
                    "the right button (Switch A) confirms and the bottom button (Switch B) goes back (read when the "
                    "game starts)");
REXCVAR_DECLARE(int32_t, gtav_resolution);
REXCVAR_DECLARE(int32_t, gtav_resolution_docked);
REXCVAR_DECLARE(int32_t, gtav_density);
REXCVAR_DECLARE(int32_t, banjo_renut_upscale_filter);
REXCVAR_DECLARE(double, gtav_lod_scale);
REXCVAR_DECLARE(bool, gtav_full_details);
REXCVAR_DECLARE(bool, gtav_60_fps);
REXCVAR_DECLARE(std::string, renut_aa_handheld);
REXCVAR_DECLARE(std::string, renut_aa_docked);
REXCVAR_DECLARE(double, gtav_radar_scale);
REXCVAR_DECLARE(double, gtav_subtitle_scale);
REXCVAR_DECLARE(int32_t, gtav_units);
REXCVAR_DECLARE(int32_t, gtav_frame_generation);
REXCVAR_DECLARE(bool, gtav_chop_trained);
REXCVAR_DECLARE(int32_t, gtav_plate_back);
#if REX_PLATFORM_SWITCH
REXCVAR_DECLARE(bool, input_xbox_layout);
REXCVAR_DECLARE(int32_t, input_gyro);
REXCVAR_DECLARE(double, input_gyro_sensitivity);
REXCVAR_DECLARE(int32_t, input_rumble_strength);
#endif

REX_EXTERN(sub_822CFB18);

namespace banjo::renut_gpu {
bool ConsoleModeDocked();
}

namespace gtav::menu {

namespace {

constexpr uint32_t kMenuPath = 0x820096E4;
constexpr uint32_t kMenuPathPage = 0x82009000;
constexpr std::string_view kOriginalPath = "common:/data/ui/pausemenu.xml";
constexpr std::string_view kPatchedPath = "game:/gtav_nx/pausemenu.xml";
constexpr uint32_t kAcceptCancelPath = 0x82036734;
constexpr uint32_t kAcceptCancelPage = 0x82036000;
constexpr std::string_view kOriginalAcceptCancel = "common:/data/control/standard_accept_cancel.meta";
constexpr std::string_view kPatchedAcceptCancel = "game:/gtav_nx/standard_accept_cancel.meta";
constexpr uint32_t kRpfKey = 0x83D2FEF8;
constexpr uint32_t kPreferences = 0x839F6138;
constexpr uint32_t kPreferenceCount = 59;
constexpr uint32_t kPreferenceNames = 0x838D5B88;
constexpr uint32_t kPreferenceNameCount = 64;
#if REX_PLATFORM_SWITCH
constexpr int kPrefVibration = 1;
#endif
constexpr int kPrefLanguage = 28;
constexpr int kLanguageRussian = 7;
constexpr int kLanguageChinese = 9;
constexpr uint32_t kPauseFlags[] = {0x839F64F1, 0x839F64DB};

constexpr uint32_t Joaat(std::string_view text, bool fold_case) {
  uint32_t h = 0;
  for (char c : text) {
    h += uint8_t(fold_case && c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

constexpr uint32_t kRestoreControlsScreen = 24;
constexpr uint32_t kRestoreDisplayScreen = 23;
constexpr uint32_t kGraphicsScreen = 132;
constexpr uint32_t kStoryScreen = 136;
constexpr uint32_t kScreensOpen = kPreferences + 0x81EC;
constexpr uint32_t kScreenOpenSize = 16, kScreenOpenId = 4;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kWarningWindow = At(0x0C83320), kPressed = At(0x0CE3F60), kJustReleased = At(0x0CE4038);
constexpr uint32_t kFrontendPad = 2, kAccept = 177, kCancel = 178, kOkButton = 2;
#if REX_PLATFORM_SWITCH
constexpr bool kGyroRows = true;
#else
constexpr bool kGyroRows = false;
#endif
#if GTAV_ONLINE
constexpr bool kOnlineTab = true;
#else
constexpr bool kOnlineTab = false;
#endif

struct Label {
  uint32_t hash;
  Words words;
};

consteval Label MakeLabel(std::string_view name, const char* english, const char* russian, const char* chinese) {
  return {Joaat(name, true), Words(english, russian, chinese)};
}

consteval Label MakeLabel(std::string_view name, const char* same) { return {Joaat(name, true), Words(same)}; }

constexpr std::array<Label, 63> kLabels = {{
    MakeLabel("GTAVNX_PANE_GFX", "Graphics", "Графика", "圖像"),
    MakeLabel("GTAVNX_RES", "Resolution (after restart)", "Разрешение (после перезапуска)", "解析度（重新啟動後生效）"),
    MakeLabel("GTAVNX_RES_0", "768x432"),
    MakeLabel("GTAVNX_RES_1", "896x504"),
    MakeLabel("GTAVNX_RES_2", "1024x576"),
    MakeLabel("GTAVNX_RES_3", "1152x648"),
    MakeLabel("GTAVNX_RES_4", "1280x720"),
    MakeLabel("GTAVNX_DENSITY", "Density", "Плотность", "密度"),
    MakeLabel("GTAVNX_DENSITY_0", "50%"),
    MakeLabel("GTAVNX_DENSITY_1", "80%"),
    MakeLabel("GTAVNX_DENSITY_2", "100%"),
    MakeLabel("GTAVNX_GYRO", "Gyro aiming", "Прицеливание гироскопом", "體感瞄準"),
    MakeLabel("GTAVNX_GYRO_SENS", "Gyro sensitivity", "Чувствительность гироскопа", "體感靈敏度"),
    MakeLabel("GTAVNX_FSR", "Upscaling", "Масштабирование", "畫面放大"),
    MakeLabel("GTAVNX_FSR_0", "Off", "Выкл.", "關"),
    MakeLabel("GTAVNX_FSR_1", "FSR Lite"),
    MakeLabel("GTAVNX_FSR_2", "FSR Full"),
    MakeLabel("GTAVNX_FSR_3", "MAKO"),
    MakeLabel("GTAVNX_FSR_4", "FSR 3.1 (sharper, heavier)", "FSR 3.1 (чётче, но тяжелее)", "FSR 3.1（更清晰，但較吃力）"),
    MakeLabel("GTAVNX_AA", "Anti-aliasing", "Сглаживание", "反鋸齒"),
    MakeLabel("GTAVNX_AA_0", "Off", "Выкл.", "關"),
    MakeLabel("GTAVNX_AA_1", "FXAA"),
    MakeLabel("GTAVNX_AA_2", "SMAA"),
    MakeLabel("GTAVNX_AA_3", "CMAA2 (smoother edges)", "CMAA2 (ровнее края)", "CMAA2（邊緣更平滑）"),
    MakeLabel("GTAVNX_AA_4", "TAA (less shimmer)", "TAA (меньше ряби)", "TAA（減少閃爍）"),
    MakeLabel("GTAVNX_DIST", "Full draw distance", "Полная дальность прорисовки", "完整可視距離"),
    MakeLabel("GTAVNX_DETAILS", "World details", "Детали мира", "世界細節"),
    MakeLabel("GTAVNX_FPS", "Frame limit", "Ограничение кадров", "影格率上限"),
    MakeLabel("GTAVNX_FPS_0", "30"),
    MakeLabel("GTAVNX_FPS_1", "60"),
    MakeLabel("GTAVNX_LSFG", "Frame generation", "Генерация кадров", "影格生成"),
    MakeLabel("GTAVNX_RUMBLE_STR", "Rumble strength", "Сила вибрации", "震動強度"),
    MakeLabel("GTAVNX_RADAR", "HUD size", "Размер интерфейса", "介面大小"),
    MakeLabel("GTAVNX_RADAR_0", "Normal", "Обычный", "標準"),
    MakeLabel("GTAVNX_RADAR_1", "Large", "Крупный", "大"),
    MakeLabel("GTAVNX_RADAR_2", "Extra Large", "Очень крупный", "特大"),
    MakeLabel("GTAVNX_SUBSIZE", "Subtitle size", "Размер субтитров", "字幕大小"),
    MakeLabel("GTAVNX_UNITS", "Units of measurement", "Единицы измерения", "測量單位"),
    MakeLabel("GTAVNX_UNITS_0", "By game language", "По языку игры", "依遊戲語言"),
    MakeLabel("GTAVNX_UNITS_1", "Kilometers", "Километры", "公里"),
    MakeLabel("GTAVNX_UNITS_2", "Miles", "Мили", "英哩"),
    MakeLabel("GTAVNX_BUTTONS", "Button layout (after restart)", "Раскладка кнопок (после перезапуска)",
              "按鍵配置（重新啟動後生效）"),
    MakeLabel("GTAVNX_BUTTONS_0", "Nintendo"),
    MakeLabel("GTAVNX_BUTTONS_1", "Xbox (Switch menus)", "Xbox (меню Switch)", "Xbox（Switch 選單）"),
    MakeLabel("GTAVNX_BUTTONS_2", "Xbox"),
    MakeLabel("GTAVNX_PANE_STORY", "Extras", "Дополнительно", "額外"),
    MakeLabel("GTAVNX_CHOP", "Chop's training", "Дрессировка Чопа", "小查訓練"),
    MakeLabel("GTAVNX_PLATE", "Own number plate", "Свой номер машины", "自訂車牌"),
    MakeLabel("GTAVNX_PLATE_NONE", "none", "нет", "無"),
    MakeLabel("GTAVNX_PLATE_BACK", "Plate style", "Фон номера", "車牌樣式"),
    MakeLabel("GTAVNX_PLATE_ASK", "Number plate", "Номер машины", "車牌"),
    MakeLabel("GTAVNX_PLATE_HELP", "Up to 8 characters: A-Z, 0-9 and spaces. Empty: as in the game",
              "До 8 знаков: A-Z, 0-9 и пробел. Пусто: как в игре", "最多8個字元：A-Z、0-9和空格。留空則恢復預設"),
    MakeLabel("GTAVNX_PLATE_BAD", "This cannot be on a plate: only the letters A-Z, digits and spaces",
              "Такого на номере быть не может: только латинские буквы A-Z, цифры и пробел",
              "車牌不能使用這些字元：只能使用A-Z、0-9和空格"),
    MakeLabel("GTAVNX_WINDOW", " "),
    MakeLabel("GTAVNX_FEED", "~a~~a~"),
    MakeLabel("PM_FRESES", "Join by Code", "Войти по коду", "輸入代碼加入"),
    MakeLabel("PM_INF_FRST", "Join by Code", "Войти по коду", "輸入代碼加入"),
    MakeLabel("PM_INF_FRSB", "Enter the code your friend gave you to join their session.",
              "Введите код, который назвал вам друг, чтобы войти в его сессию.", "輸入好友提供的代碼，加入對方的戰局。"),
    MakeLabel("PM_CRESES", "Invite a Friend", "Позвать друга", "邀請好友"),
    MakeLabel("PM_INF_CRST", "Invite a Friend", "Позвать друга", "邀請好友"),
    MakeLabel("PM_INF_CRSB", "Open your session to a friend and get a code for them. The game does not use the internet until then.",
              "Откройте свою сессию для друга и получите для него код. До этого игра не выходит в интернет.",
              "開放您的戰局給好友，並取得代碼。在此之前，遊戲不會使用網際網路。"),
    MakeLabel("PM_INF_PLYB", "View all of the players in your session. You can spectate or kick them.",
              "Здесь приведен список всех игроков в вашей сессии. За ними можно наблюдать, их можно выгнать.",
              "檢視您目前戰局中的所有玩家。您可以旁觀或踢出他們。"),
    MakeLabel("NOT_CONNECTED", "Press ~INPUT_FRONTEND_ACCEPT~ to open GTA Online.",
              "Нажмите ~INPUT_FRONTEND_ACCEPT~, чтобы открыть GTA Online.", "按 ~INPUT_FRONTEND_ACCEPT~ 開啟 GTA 線上模式。"),
}};

constexpr size_t LabelIndex(std::string_view name) {
  for (size_t i = 0; i < kLabels.size(); ++i)
    if (kLabels[i].hash == Joaat(name, true)) return i;
  return kLabels.size();
}

using ByHash = std::pair<uint32_t, uint32_t>;

template <size_t N>
consteval std::array<ByHash, N> Sorted(std::array<ByHash, N> pairs) {
  std::ranges::sort(pairs);
  return pairs;
}

template <size_t N>
const uint32_t* Find(const std::array<ByHash, N>& pairs, uint32_t hash) {
  const auto it = std::ranges::lower_bound(pairs, hash, {}, &ByHash::first);
  return it != pairs.end() && it->first == hash ? &it->second : nullptr;
}

constexpr std::array<ByHash, kLabels.size()> kLabelsByHash = [] {
  std::array<ByHash, kLabels.size()> pairs{};
  for (size_t i = 0; i < pairs.size(); ++i) pairs[i] = {kLabels[i].hash, uint32_t(i)};
  std::ranges::sort(pairs);
  return pairs;
}();

consteval ByHash Instead(std::string_view text, std::string_view shown) { return {Joaat(text, true), Joaat(shown, true)}; }

constexpr std::array<ByHash, 18> kTextsInstead = Sorted<18>({{
    Instead("PCARD_JOIN_SC", "PCARD_NO_CREW"),
    Instead("TOOLTIPS_91", "TOOLTIPS_106"),
    Instead("TOOLTIPS_96", "TOOLTIPS_95"),
    Instead("TOOLTIPS_98", "TOOLTIPS_94"),
    Instead("TOOLTIPS_100", "TOOLTIPS_103"),
    Instead("TOOLTIPS_107", "TOOLTIPS_106"),
    Instead("TOOLTIPS_108", "TOOLTIPS_142"),
    Instead("TOOLTIPS_109", "TOOLTIPS_131"),
    Instead("TOOLTIPS_113", "TOOLTIPS_135"),
    Instead("TOOLTIPS_121", "TOOLTIPS_142"),
    Instead("TOOLTIPS_122", "TOOLTIPS_118"),
    Instead("TOOLTIPS_123", "TOOLTIPS_164"),
    Instead("TOOLTIPS_124", "TOOLTIPS_103"),
    Instead("TOOLTIPS_132", "TOOLTIPS_165"),
    Instead("TOOLTIPS_133", "TOOLTIPS_95"),
    Instead("TOOLTIPS_136", "TOOLTIPS_164"),
    Instead("TOOLTIPS_139", "TOOLTIPS_131"),
    Instead("TOOLTIPS_145", "TOOLTIPS_87"),
}});

constexpr size_t kPlateLabel = LabelIndex("GTAVNX_PLATE");
constexpr size_t kNoPlateLabel = LabelIndex("GTAVNX_PLATE_NONE");
constexpr uint32_t kPlateLabelSize = 128;
constexpr size_t kWindowLabel = LabelIndex("GTAVNX_WINDOW");
constexpr uint32_t kWindowTextSize = 1024;

constexpr Words kNoFrameFiles{
    "Frame generation needs files from the program Lossless Scaling, and they are not on the SD card. The port's README "
    "says how to get them. Frame generation is off.",
    "Для генерации кадров нужны файлы из программы Lossless Scaling, а на карте памяти их нет. Как их получить, написано в "
    "README порта. Генерация кадров выключена.",
    "影格生成需要 Lossless Scaling 程式的檔案，但記憶卡中沒有這些檔案。取得方法請看本移植版的 README。影格生成已關閉。"};
constexpr Words kBadFrameFiles{
    "The console could not prepare the files from Lossless Scaling. Make them on a computer, as the port's README says. "
    "Frame generation is off.",
    "Консоль не смогла подготовить файлы из Lossless Scaling. Сделайте их на компьютере, как написано в README порта. "
    "Генерация кадров выключена.",
    "主機無法準備 Lossless Scaling 的檔案。請依照本移植版的 README 在電腦上製作。影格生成已關閉。"};

struct ValueLabel {
  size_t row;
  uint32_t shown, instead;
};

constexpr ValueLabel MakeValueLabel(size_t row, std::string_view shown, std::string_view instead) {
  return {row, Joaat(shown, true), Joaat(instead, true)};
}

constexpr std::array<ValueLabel, 10> kValueLabels = {{
    MakeValueLabel(kFrameRateRow, "MO_OFF", "GTAVNX_FPS_0"),
    MakeValueLabel(kFrameRateRow, "MO_ON", "GTAVNX_FPS_1"),
    MakeValueLabel(kUnitsRow, "GTAVNX_RADAR_0", "GTAVNX_UNITS_0"),
    MakeValueLabel(kUnitsRow, "GTAVNX_RADAR_1", "GTAVNX_UNITS_1"),
    MakeValueLabel(kUnitsRow, "GTAVNX_RADAR_2", "GTAVNX_UNITS_2"),
    MakeValueLabel(kPlateBackRow, "GTAVNX_RES_0", "CMOD_PLA_0"),
    MakeValueLabel(kPlateBackRow, "GTAVNX_RES_1", "CMOD_PLA_1"),
    MakeValueLabel(kPlateBackRow, "GTAVNX_RES_2", "CMOD_PLA_2"),
    MakeValueLabel(kPlateBackRow, "GTAVNX_RES_3", "CMOD_PLA_3"),
    MakeValueLabel(kPlateBackRow, "GTAVNX_RES_4", "CMOD_PLA_4"),
}};

constexpr size_t kFirstResolutionLabel = LabelIndex("GTAVNX_RES_0");
constexpr std::array<const char*, kDockedResolutions.size()> kDockedResolutionLabels = {
    "896x504", "1152x648", "1280x720", "1600x900", "1920x1080"};
static_assert(LabelIndex("GTAVNX_RES_4") == kFirstResolutionLabel + kDockedResolutionLabels.size() - 1);

std::filesystem::path g_game_root;
std::filesystem::path g_update_root;
std::filesystem::path g_user_root;
std::atomic<bool> g_installed{false};
std::mutex g_sync_mutex;
RowValues g_shown{};
bool g_shown_docked = false;
std::array<uint32_t, kMenuRows.size()> g_pref_index{};
uint32_t g_sentinel_index = 0;
bool g_shown_valid = false;
bool g_window_open = false;
bool g_window_buttons_free = false;
constexpr uint32_t kSentinelValue = 0x5A5A;
std::mutex g_labels_mutex;
std::array<std::array<uint32_t, 3>, kLabels.size()> g_label_guest{};
uint32_t g_plate_guest = 0;
uint32_t g_window_guest = 0;
std::array<uint32_t, kDockedResolutionLabels.size()> g_docked_label_guest{};

uint32_t Be32(const uint8_t* p) {
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

void StoreBe32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

int AaIndex(std::string_view value) {
  const auto same = [](char a, char b) { return std::tolower(uint8_t(a)) == std::tolower(uint8_t(b)); };
  for (size_t i = 0; i < kAaModes.size(); ++i)
    if (std::ranges::equal(value, std::string_view(kAaModes[i]), same)) return int(i);
  return 0;
}

Cvars ReadCvars() {
  Cvars c;
  c.resolution = REXCVAR_GET(gtav_resolution);
  c.resolution_docked = REXCVAR_GET(gtav_resolution_docked);
  c.docked = banjo::renut_gpu::ConsoleModeDocked();
  c.density = REXCVAR_GET(gtav_density);
  c.upscale_filter = REXCVAR_GET(banjo_renut_upscale_filter);
  c.aa_mode = AaIndex(REXCVAR_GET(renut_aa_handheld));
  c.draw_distance = REXCVAR_GET(gtav_lod_scale);
  c.full_details = REXCVAR_GET(gtav_full_details);
  c.radar_scale = REXCVAR_GET(gtav_radar_scale);
  c.subtitle_scale = REXCVAR_GET(gtav_subtitle_scale);
  c.frame_generation = REXCVAR_GET(gtav_frame_generation) != 0;
  c.sixty_fps = REXCVAR_GET(gtav_60_fps);
  c.units = REXCVAR_GET(gtav_units);
  c.chop_trained = REXCVAR_GET(gtav_chop_trained);
  c.plate_back = REXCVAR_GET(gtav_plate_back);
#if REX_PLATFORM_SWITCH
  c.gyro_mode = REXCVAR_GET(input_gyro);
  c.gyro_sensitivity = REXCVAR_GET(input_gyro_sensitivity);
  c.rumble_strength = REXCVAR_GET(input_rumble_strength);
  c.xbox_buttons = REXCVAR_GET(input_xbox_layout);
  c.switch_accept_cancel = REXCVAR_GET(gtav_switch_accept_cancel);
#else
  c.gyro_mode = 0;
  c.gyro_sensitivity = 1.0;
  c.rumble_strength = 100;
  c.xbox_buttons = false;
  c.switch_accept_cancel = false;
#endif
  return c;
}

void WriteCvars(const Cvars& c) {
  REXCVAR_SET(gtav_resolution, c.resolution);
  REXCVAR_SET(gtav_resolution_docked, c.resolution_docked);
  REXCVAR_SET(gtav_density, c.density);
  REXCVAR_SET(banjo_renut_upscale_filter, c.upscale_filter);
  if (c.aa_mode != AaIndex(REXCVAR_GET(renut_aa_handheld))) {
    REXCVAR_SET(renut_aa_handheld, std::string(kAaModes[size_t(c.aa_mode)]));
    REXCVAR_SET(renut_aa_docked, std::string(kAaModes[size_t(c.aa_mode)]));
  }
  REXCVAR_SET(gtav_lod_scale, c.draw_distance);
  REXCVAR_SET(gtav_full_details, c.full_details != 0);
  REXCVAR_SET(gtav_radar_scale, c.radar_scale);
  REXCVAR_SET(gtav_subtitle_scale, c.subtitle_scale);
  REXCVAR_SET(gtav_60_fps, c.sixty_fps);
  settings::ApplyFrameLimit();
  REXCVAR_SET(gtav_frame_generation, c.frame_generation ? settings::kFrameGenerationOn : 0);
  settings::ApplyFrameGeneration();
  REXCVAR_SET(gtav_units, c.units);
  REXCVAR_SET(gtav_chop_trained, c.chop_trained);
  REXCVAR_SET(gtav_plate_back, c.plate_back);
#if REX_PLATFORM_SWITCH
  REXCVAR_SET(input_gyro, c.gyro_mode);
  REXCVAR_SET(input_gyro_sensitivity, c.gyro_sensitivity);
  REXCVAR_SET(input_rumble_strength, c.rumble_strength);
  REXCVAR_SET(input_xbox_layout, c.xbox_buttons);
  REXCVAR_SET(gtav_switch_accept_cancel, c.switch_accept_cancel);
#endif
}

uint32_t GuestText(uint32_t& at, const char* text) {
  if (!at) {
    const size_t size = std::strlen(text) + 1;
    auto* memory = REX_KERNEL_MEMORY();
    at = memory->SystemHeapAlloc(uint32_t(size));
    std::memcpy(memory->TranslateVirtual<uint8_t*>(at), text, size);
  }
  return at;
}

const char* LabelText(size_t index, uint32_t language) {
  const Words& words = kLabels[index].words;
  return language == kLanguageRussian ? words.ru : language == kLanguageChinese ? words.zh : words.en;
}

uint32_t PlateLabel(uint32_t language) {
  auto* memory = REX_KERNEL_MEMORY();
  if (!g_plate_guest) g_plate_guest = memory->SystemHeapAlloc(kPlateLabelSize);
  const std::string plate = ifruit::OwnPlate();
  const std::string text = std::string(LabelText(kPlateLabel, language)) + ": " +
                           (plate.empty() ? LabelText(kNoPlateLabel, language) : plate);
  std::memcpy(memory->TranslateVirtual<char*>(g_plate_guest), text.c_str(), text.size() + 1);
  return g_plate_guest;
}

uint32_t GuestLabel(uint8_t* base, size_t index) {
  const uint32_t language = Be32(base + kPreferences + 4 * kPrefLanguage);
  std::lock_guard lock(g_labels_mutex);
  if (index == kPlateLabel) return PlateLabel(language);
  if (index == kWindowLabel && g_window_guest) return g_window_guest;
  const size_t docked = index - kFirstResolutionLabel;
  if (docked < kDockedResolutionLabels.size() && banjo::renut_gpu::ConsoleModeDocked())
    return GuestText(g_docked_label_guest[docked], kDockedResolutionLabels[docked]);
  const Words& words = kLabels[index].words;
  if (language == kLanguageRussian) return GuestText(g_label_guest[index][1], words.ru);
  if (language == kLanguageChinese) return GuestText(g_label_guest[index][2], words.zh);
  return GuestText(g_label_guest[index][0], words.en);
}

std::array<uint8_t, 32> ArchiveKey() {
  std::array<uint8_t, 32> key;
  std::memcpy(key.data(), REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(kRpfKey), key.size());
  return key;
}

std::optional<uint32_t> PreferenceIndex(const uint8_t* names, std::string_view name) {
  const uint32_t hash = Joaat(name, false);
  for (uint32_t i = 0; i < kPreferenceNameCount; ++i) {
    const uint8_t* pair = names + 8 * i;
    if (Be32(pair) == hash && Be32(pair + 4) < kPreferenceCount) return Be32(pair + 4);
  }
  return std::nullopt;
}

bool FindPreferences() {
  const uint8_t* names = REX_KERNEL_MEMORY()->TranslateVirtual<uint8_t*>(kPreferenceNames);
  for (size_t row = 0; row < kMenuRows.size(); ++row) {
    const std::optional<uint32_t> index = PreferenceIndex(names, kMenuRows[row].pref);
    if (!index) {
      REXLOG_WARN("[menu] the game does not know {}: the game's pause menu is left as it is", kMenuRows[row].pref);
      return false;
    }
    g_pref_index[row] = *index;
  }
  const std::optional<uint32_t> sentinel = PreferenceIndex(names, "PREF_SIXAXIS_AFTERTOUCH");
  if (!sentinel) {
    REXLOG_WARN("[menu] the game does not know PREF_SIXAXIS_AFTERTOUCH: the game's pause menu is left as it is");
    return false;
  }
  g_sentinel_index = *sentinel;
  return true;
}

bool SwapAcceptCancel() { return SwapMenuAcceptCancel(); }

bool InstallAcceptCancel(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  if (!SwapAcceptCancel()) return false;

  auto* memory = REX_KERNEL_MEMORY();
  char* path = memory->TranslateVirtual<char*>(kAcceptCancelPath);
  if (std::string_view(path, kOriginalAcceptCancel.size() + 1) !=
      std::string_view(kOriginalAcceptCancel.data(), kOriginalAcceptCancel.size() + 1)) {
    REXLOG_WARN("[menu] standard_accept_cancel.meta path mismatch: left as it is");
    return false;
  }

  const std::array<uint8_t, 32> key = ArchiveKey();
  const auto update = update_root / "update.rpf";
  std::error_code error;
  std::optional<std::string> meta;
  std::string source;
  if (std::filesystem::exists(update, error)) {
    meta = ReadRpfFile(update, "standard_accept_cancel.meta", key);
    source = update.filename().string();
  }
  if (!meta) {
    const auto common = game_root / "common.rpf";
    meta = ReadRpfFile(common, "standard_accept_cancel.meta", key);
    source = common.filename().string();
  }
  if (!meta) {
    REXLOG_WARN("[menu] standard_accept_cancel.meta not found in update.rpf or common.rpf: left as it is");
    return false;
  }

  constexpr std::string_view kDown = "<Item>RDOWN</Item>";
  constexpr std::string_view kRight = "<Item>RRIGHT</Item>";
  const std::string_view input = *meta;
  std::string patched;
  patched.reserve(input.size());
  size_t down_count = 0;
  size_t right_count = 0;
  size_t pos = 0;
  size_t copied = 0;
  while ((pos = input.find("<Item>", pos)) != std::string_view::npos) {
    const auto tail = input.substr(pos);
    if (tail.starts_with(kDown)) {
      patched.append(input.substr(copied, pos - copied));
      patched.append(kRight);
      pos += kDown.size();
      copied = pos;
      ++down_count;
    } else if (tail.starts_with(kRight)) {
      patched.append(input.substr(copied, pos - copied));
      patched.append(kDown);
      pos += kRight.size();
      copied = pos;
      ++right_count;
    } else {
      pos += std::string_view("<Item>").size();
    }
  }
  if (!down_count || !right_count) {
    REXLOG_WARN("[menu] standard_accept_cancel.meta from {} missing RDOWN or RRIGHT entries: left as it is", source);
    return false;
  }
  patched.append(input.substr(copied));

  const auto file = game_root / "gtav_nx" / "standard_accept_cancel.meta";
  std::filesystem::create_directories(file.parent_path(), error);
  std::ofstream out(file, std::ios::binary);
  out.write(patched.data(), std::streamsize(patched.size()));
  out.close();
  if (!out) {
    REXLOG_WARN("[menu] cannot write {}: left as it is", file.string());
    return false;
  }
  if (!REX_KERNEL_FS()->RefreshPath("game:\\gtav_nx\\standard_accept_cancel.meta")) {
    REXLOG_WARN("[menu] the game does not see {}: left as it is", file.string());
    return false;
  }

  auto* heap = memory->LookupHeap(kAcceptCancelPath);
  uint32_t old = 0;
  heap->Protect(kAcceptCancelPage, 0x1000, rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, &old);
  std::memset(path, 0, kOriginalAcceptCancel.size() + 1);
  std::memcpy(path, kPatchedAcceptCancel.data(), kPatchedAcceptCancel.size());
  heap->Protect(kAcceptCancelPage, 0x1000, old);
  REXLOG_INFO("[menu] standard_accept_cancel.meta from {} ({} bytes, {} swaps) redirected to Switch A=accept/B=cancel",
              source, patched.size(), down_count + right_count);
  return true;
}

void Install(const std::filesystem::path& game_root, const std::filesystem::path& update_root) {
  auto* memory = REX_KERNEL_MEMORY();
  char* path = memory->TranslateVirtual<char*>(kMenuPath);
  if (std::string_view(path, kOriginalPath.size() + 1) != std::string_view(kOriginalPath.data(), kOriginalPath.size() + 1)) {
    REXLOG_WARN("[menu] not the TU27 image: the game's pause menu is left as it is");
    return;
  }
  if (!FindPreferences()) return;
  const std::array<uint8_t, 32> key = ArchiveKey();
  const auto archive = PauseMenuArchive(game_root, update_root);
  const std::string source = archive.filename().string();
  const std::optional<std::string> xml = ReadRpfFile(archive, "pausemenu.xml", key);
  if (!xml) {
    REXLOG_WARN("[menu] pausemenu.xml not read from {}: the game's pause menu is left as it is", source);
    return;
  }
  const std::optional<std::string> patched = PatchPauseMenu(*xml, kGyroRows, kOnlineTab, SwapAcceptCancel());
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
  if (!REX_KERNEL_FS()->RefreshPath("game:\\gtav_nx\\pausemenu.xml")) {
    REXLOG_WARN("[menu] the game does not see {}: the game's pause menu is left as it is", file.string());
    return;
  }
  auto* heap = memory->LookupHeap(kMenuPath);
  uint32_t old = 0;
  heap->Protect(kMenuPathPage, 0x1000, rex::memory::kMemoryProtectRead | rex::memory::kMemoryProtectWrite, &old);
  std::memset(path, 0, kOriginalPath.size() + 1);
  std::memcpy(path, kPatchedPath.data(), kPatchedPath.size());
  heap->Protect(kMenuPathPage, 0x1000, old);
  g_installed = true;
  REXLOG_INFO("[menu] pausemenu.xml from {} ({} bytes) with the language row and the Graphics screen; settings in "
              "slots {} {} {} {}",
              source, patched->size(), g_pref_index[0], g_pref_index[1], g_pref_index[2], g_pref_index[3]);
}

void ShowRows(uint8_t* prefs, const Cvars& cvars) {
  for (size_t row = 0; row < kMenuRows.size(); ++row) {
    g_shown[row] = ToPref(int(row), cvars);
    StoreBe32(prefs + 4 * g_pref_index[row], uint32_t(g_shown[row]));
  }
  g_shown_docked = cvars.docked;
#if REX_PLATFORM_SWITCH
  StoreBe32(prefs + 4 * kPrefVibration, cvars.rumble_strength > 0 ? 1u : 0u);
#endif
  StoreBe32(prefs + 4 * g_sentinel_index, kSentinelValue);
  g_shown_valid = true;
}

void RestoreControlDefaults(uint8_t* base) {
  std::lock_guard lock(g_sync_mutex);
  rex::cvar::ResetToDefault("input_gyro");
  rex::cvar::ResetToDefault("input_gyro_sensitivity");
  rex::cvar::ResetToDefault("input_rumble_strength");
  rex::cvar::ResetToDefault("input_xbox_layout");
  rex::cvar::ResetToDefault("gtav_switch_accept_cancel");
  ShowRows(base + kPreferences, ReadCvars());
  settings::Save();
  REXLOG_INFO("[menu] gyro, rumble and button layout restored to the defaults");
}

void ShowScreen(PPCContext& ctx, uint8_t* base, uint32_t screen) {
  const PPCContext saved = ctx;
  ctx.r3.u64 = screen;
  ctx.r4.u64 = 1;
  sub_822CFB18(ctx, base);
  ctx = saved;
}

uint32_t OpenScreen(const uint8_t* base) {
  const uint8_t* open = base + kScreensOpen;
  const uint32_t count = uint32_t(open[4]) << 8 | open[5];
  return count ? Be32(base + Be32(open) + (count - 1) * kScreenOpenSize + kScreenOpenId) : 0;
}

PPCFunc* Native(uint32_t address) { return REX_KERNEL_STATE()->function_dispatcher()->GetFunction(address); }

void OpenWindow(const uint8_t* base, const Words& words) {
  SetWindowText(In(LanguageRow(base), words));
  g_window_open = true;
  g_window_buttons_free = false;
}

void KeepWindow(PPCContext& ctx, uint8_t* base) {
  static PPCFunc* const warning = Native(kWarningWindow);
  static PPCFunc* const pressed = Native(kPressed);
  static PPCFunc* const just_released = Native(kJustReleased);
  constexpr char kTitle[] = "GTAVNX_LSFG", kText[] = "GTAVNX_WINDOW";
  const uint32_t title = ((ctx.r1.u32 - 512) & ~15u) + 400, text = title + 24;
  std::memcpy(base + title, kTitle, sizeof(kTitle));
  std::memcpy(base + text, kText, sizeof(kText));
  script::Call(ctx, base, warning, {title, text, kOkButton, 0, 0, ~0u, 0, 0, 1});
  const auto either = [&](PPCFunc* control) {
    return ((script::Call(ctx, base, control, {kFrontendPad, kAccept}) |
             script::Call(ctx, base, control, {kFrontendPad, kCancel})) & 0xFF) != 0;
  };
  const bool released = either(just_released);
  if (!g_window_buttons_free) {
    g_window_buttons_free = !released && !either(pressed);
    return;
  }
  if (released) g_window_open = false;
}

void AskForFrameFiles() {
  using namespace renut::gpu;
  lsfg_status::SetCache(lsfg_status::CachePhase::kUnknown);
  if (const auto prepare = lsfg_status::g_prepare.load(std::memory_order_acquire)) prepare(true);
}

void WatchFrameFiles(PPCContext& ctx, uint8_t* base) {
  using namespace renut::gpu;
  if (!REXCVAR_GET(gtav_frame_generation)) return;
  const lsfg_status::CacheStatus files = lsfg_status::Cache();
  if (files.phase != lsfg_status::CachePhase::kNoDll && files.phase != lsfg_status::CachePhase::kFailed) return;
  lsfg_status::SetCache(lsfg_status::CachePhase::kUnknown);
  {
    std::lock_guard lock(g_sync_mutex);
    REXCVAR_SET(gtav_frame_generation, 0);
    settings::ApplyFrameGeneration();
    settings::Save();
    ShowRows(base + kPreferences, ReadCvars());
  }
  REXLOG_WARN("[menu] frame generation is turned off: {}", files.detail.empty() ? "no files from Lossless Scaling" : files.detail);
  if (OpenScreen(base) == kGraphicsScreen) ShowScreen(ctx, base, kGraphicsScreen);
  OpenWindow(base, files.phase == lsfg_status::CachePhase::kNoDll ? kNoFrameFiles : kBadFrameFiles);
}

void TickWindow(PPCContext& ctx, uint8_t* base) {
  if (!g_installed.load(std::memory_order_acquire) || !PauseMenuOpen(base)) {
    g_window_open = false;
    return;
  }
  WatchFrameFiles(ctx, base);
  if (g_window_open) KeepWindow(ctx, base);
}

}  // namespace

void ShowStoryScreen(PPCContext& ctx, uint8_t* base) {
  if (PauseMenuOpen(base)) ShowScreen(ctx, base, kStoryScreen);
}

int LanguageRow(const uint8_t* base) {
  const uint32_t language = Be32(base + kPreferences + 4 * kPrefLanguage);
  return language == kLanguageRussian ? kRussianRow : language == kLanguageChinese ? kTraditionalChineseRow : 0;
}

void SetWindowText(const std::string& text) {
  std::lock_guard lock(g_labels_mutex);
  auto* memory = REX_KERNEL_MEMORY();
  if (!g_window_guest) g_window_guest = memory->SystemHeapAlloc(kWindowTextSize);
  std::memcpy(memory->TranslateVirtual<char*>(g_window_guest), text.c_str(), text.size() + 1);
}

bool PauseMenuOpen(const uint8_t* base) { return base[kPauseFlags[0]] || base[kPauseFlags[1]]; }

void SyncPreferences(uint8_t* base) {
  if (!g_installed.load(std::memory_order_acquire)) return;
  std::lock_guard lock(g_sync_mutex);
  uint8_t* prefs = base + kPreferences;
  Cvars cvars = ReadCvars();
  if (g_shown_valid && PauseMenuOpen(base) && cvars.docked == g_shown_docked) {
    if (Be32(prefs + 4 * g_sentinel_index) != kSentinelValue) {
      REXLOG_INFO("[menu] the game reloaded profile preferences: the port settings are kept");
    } else {
      RowValues now;
      for (size_t row = 0; row < now.size(); ++row) now[row] = int(Be32(prefs + 4 * g_pref_index[row]));
      const int changed = ChangedRow(g_shown, now);
      if (changed < 0 && now == g_shown) return;
      if (changed < 0) {
        REXLOG_INFO("[menu] the game rewrote several port rows at once: the port settings are kept");
      } else {
        FromPref(changed, now[size_t(changed)], cvars);
        WriteCvars(cvars);
        settings::Save();
        REXLOG_INFO("[menu] {} = {}", kMenuRows[size_t(changed)].label, now[size_t(changed)]);
      }
    }
  }
  ShowRows(prefs, cvars);
  hud::ApplyHudScale(base);
}

void Configure(const std::filesystem::path& game_root, const std::filesystem::path& update_root,
               const std::filesystem::path& user_root) {
  g_game_root = game_root;
  g_update_root = update_root;
  g_user_root = user_root;
}

void ApplySavedLanguage(const std::filesystem::path& user_root) {
  if (!REXCVAR_GET(gtav_game_menu) || REXCVAR_GET(language) != "System") return;
  std::ifstream in(user_root / "545408A7" / "profile" / "User" / "63E83FFF", std::ios::binary);
  const std::vector<uint8_t> profile{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  const std::optional<uint32_t> language = ProfileLanguage(profile);
  if (!language) {
    REXLOG_INFO("[menu] no language in the saved profile: the game starts in the console's language");
    return;
  }
  rex::system::OverrideLanguage(*language);
  REXLOG_INFO("[menu] the game starts in the language of the saved profile ({})", *language);
}

}  // namespace gtav::menu

REX_EXTERN(__imp__sub_827D1778);
REX_HOOK_RAW(sub_827D1778) {
  if (ctx.r4.u32 == gtav::menu::kAcceptCancelPath && gtav::menu::SwapAcceptCancel()) {
    static std::atomic<bool> installed{false};
    static std::mutex install_mutex;

    if (!installed.load(std::memory_order_acquire)) {
      std::lock_guard lock(install_mutex);
      if (!installed.load(std::memory_order_relaxed) &&
          gtav::menu::InstallAcceptCancel(gtav::menu::g_game_root, gtav::menu::g_update_root))
        installed.store(true, std::memory_order_release);
    }
  }
  __imp__sub_827D1778(ctx, base);
}

REX_EXTERN(__imp__sub_822C29A0);
REX_HOOK_RAW(sub_822C29A0) {
  static std::once_flag once;
  std::call_once(once, [] {
    gtav::StopOnCutArchive(gtav::menu::g_game_root, gtav::menu::g_user_root, gtav::menu::ArchiveKey());
    if (REXCVAR_GET(gtav_game_menu)) gtav::menu::Install(gtav::menu::g_game_root, gtav::menu::g_update_root);
  });
  __imp__sub_822C29A0(ctx, base);
}

REX_EXTERN(__imp__sub_822D0210);
REX_HOOK_RAW(sub_822D0210) {
  const uint32_t screen = ctx.r3.u32;
  if (gtav::menu::g_installed.load(std::memory_order_acquire) && gtav::menu::kGyroRows &&
      screen == gtav::menu::kRestoreControlsScreen)
    gtav::menu::RestoreControlDefaults(base);
  if (screen == gtav::menu::kStoryScreen) gtav::ifruit::AskPlate(ctx, base);
  if (screen != gtav::menu::kRestoreDisplayScreen || !gtav::menu::g_installed.load(std::memory_order_acquire))
    return __imp__sub_822D0210(ctx, base);
  std::lock_guard lock(gtav::menu::g_sync_mutex);
  __imp__sub_822D0210(ctx, base);
  gtav::menu::ShowRows(base + gtav::menu::kPreferences, gtav::menu::ReadCvars());
}

REX_EXTERN(__imp__sub_822F0008);
REX_HOOK_RAW(sub_822F0008) {
  __imp__sub_822F0008(ctx, base);
  gtav::ifruit::TickKeyboard(ctx, base);
  gtav::menu::TickWindow(ctx, base);
}

namespace {
thread_local uint32_t t_row_preference = UINT32_MAX;
}  // namespace

REX_EXTERN(__imp__sub_822ADC48);
REX_HOOK_RAW(sub_822ADC48) {
  const uint32_t preference = ctx.r3.u32;
  __imp__sub_822ADC48(ctx, base);
  if (!gtav::menu::g_installed.load(std::memory_order_acquire) ||
      preference != gtav::menu::g_pref_index[gtav::menu::kFrameGenerationRow])
    return;
  gtav::menu::SyncPreferences(base);
  if (!REXCVAR_GET(gtav_frame_generation)) return;
  gtav::menu::AskForFrameFiles();
  gtav::menu::WatchFrameFiles(ctx, base);
}

REX_EXTERN(__imp__sub_822B07F0);
REX_HOOK_RAW(sub_822B07F0) {
  t_row_preference = ctx.r6.u32;
  __imp__sub_822B07F0(ctx, base);
}

REX_EXTERN(__imp__sub_822A0AB8);
REX_HOOK_RAW(sub_822A0AB8) {
  if (gtav::menu::g_installed.load(std::memory_order_acquire)) {
    for (const auto& label : gtav::menu::kValueLabels) {
      if (t_row_preference != gtav::menu::g_pref_index[label.row] || ctx.r3.u32 != label.shown) continue;
      ctx.r3.u64 = label.instead;
      break;
    }
  }
  __imp__sub_822A0AB8(ctx, base);
}

REX_EXTERN(__imp__sub_82EE1CA8);
REX_HOOK_RAW(sub_82EE1CA8) {
  uint32_t hash = ctx.r4.u32;
  if (const uint32_t* label = gtav::menu::Find(gtav::menu::kLabelsByHash, hash)) {
    ctx.r3.u64 = gtav::menu::GuestLabel(base, *label);
    return;
  }
  if (const uint32_t* text = gtav::menu::Find(gtav::menu::kTextsInstead, hash)) ctx.r4.u64 = hash = *text;
  __imp__sub_82EE1CA8(ctx, base);
  ctx.r3.u64 = gtav::units::Text(base, hash, ctx.r3.u32);
}
