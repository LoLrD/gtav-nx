// blur-nx (2026-11-18): the game menu (game_menu.h).
#include "game_menu.h"
#include "menu_row_rule.h"  // port 1318 (tested: tools/tests/menu_row_rule_test.cpp)

#include <algorithm>
#include <array>
#include <atomic>  // pgr4-nx (2026-12-11): g_lsfg_pause
#include <cfloat>
#include <cmath>
#include <string>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

#include <imgui.h>

#include <rex/cvar.h>
#include <rex/input/input_system.h>  // port 1570
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/string.h>
#include <rex/system/achievement_manager.h>
#include <rex/system/kernel_state.h>
#include <rex/ui/imgui_drawer.h>
#include <rex/ui/immediate_drawer.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/overlay/achievement_icon_cache.h>

#if BANJO_RENUT_RENDERER
#include "game_menu_fonts_packed.h"  // port 1920: Dear ImGui's misc/fonts as zstd frames (tools/pack_bytes.py)
#include "renut_engine/packed_bytes.h"
#else
#include "game_menu_fonts.h"
#endif
#include "renut_engine/gpu/backend/lsfg_status.h"  // ports 1118 and 1120: what LSFG is doing, for its rows' footer
#include "renut_engine/gpu/banjo_renut_tuning.h"  // port 540: MsaaPerMode / SmaaPerMode
#include "game_menu_rumble.h"  // port 1570: the Rumble strength row's texts and steps
#include "game_menu_cmaa2.h"  // port 2060
#include "game_menu_taa.h"  // port 1866: TAA's rows
#include "game_menu_text.h"  // blur-nx (2026-11-18): the menu's text in the Xbox 360's twelve languages
#if BANJO_RENUT_RENDERER
namespace renut::gpu {
std::string OverlayDiag();  // port 436 (Theft4-NX's U21): overlay/overlay_drawer.cpp, the presents that drew the menus
}  // namespace renut::gpu
#endif

#include <rex/system/flags.h>              // rex::system::EffectiveLanguage
#include <rex/system/util/xdbf_utils.h>    // the game's own languages (its XDBF)  // blur-nx (2026-11-18): Dear ImGui's misc/fonts, embedded by CMake (app/CMakeLists.txt)

#if REX_PLATFORM_SWITCH
#include <rex/input/switch/switch_input_driver.h>  // rex::input::nx::RebuildButtonMaps

// libnx's shared font service (switch.h is not included: its types clash with the SDK's). pl.h's PlFontData.
extern "C" {
struct BlurPlFontData {
  uint32_t type, offset, size;
  void* address;
};
uint32_t plInitialize(int service_type);
uint32_t plGetSharedFontByType(BlurPlFontData* font, int shared_font_type);
int RexSwitchApplyFourCoreMode(int on);  // threading_switch.cpp: the forwarder's NPDM written or removed
}
#endif

// blur-nx (2026-11-18): the menu's colour and font, both at once (the font: the atlas made again between frames).
REXCVAR_DEFINE_STRING(menu_color, "Green", "UI",
                      "The game menu's colour: Green, Yellow, Red, Blue, Purple, Pink, Orange, White or Rainbow");
// Port 1318 (PES18-NX, JohnJames29, 2026-12-27): for a port whose game is locked to a setting, or cannot use one.
REXCVAR_DEFINE_BOOL(menu_apply_at_once, true, "UI",
                    "The game menu's resolution and MSAA rows change the game while the menu is open (of presses close together the last one is "
                    "taken). false: when the menu closes")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);  // port 1980
REXCVAR_DEFINE_STRING(menu_hidden_rows, "", "UI",
                      "The game menu's settings left out of it, by their keys, comma-separated (for example "
                      "\"renut_lsfg_mode, ssasr_brightness\"); they keep what the file says. Empty: every row")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);
// Port 700 (Street12-NX v0.91.0, 2026-11-28, GPL-3.0): the console's shared fonts can be left alone. An emulator without the
// system archives (Ryujinx with keys and no firmware) throws at the first pl request and the run ends; with this off the menu
// uses its own font only (System falls back to Roboto, no merged glyphs). On: as before.
REXCVAR_DEFINE_BOOL(menu_shared_fonts, true, "UI",
                    "The game menu takes the console's shared fonts (System, and the CJK / Cyrillic glyphs merged into "
                    "the others). false: its own fonts only (an emulator without the system archives)");
REXCVAR_DEFINE_STRING(menu_font, "System", "UI",
                      "The game menu's font: System (the console's own), Pixel (the debug overlay's ProggyTiny), "
                      "Roboto, Karla or Cousine. The menu changes it at once (the ImGui drawer's RequestFontRebuild)");
// Port 180 (the user, 2026-11-18: the black background's opacity as an option, in the toml and in the menu under the
// font and the colour): the window's black, read at every frame.
REXCVAR_DEFINE_INT32(menu_background_opacity, 80, "UI",
                     "The game menu's black background, in percent opaque: 0 (the game shows through) to 100; 80 by "
                     "default (the user's choice; the menu's first look was 97). The menu changes it at once");

// blur_keys.cpp: the frame cap from the next frame, and the one in force.
void BlurSetFrameCapLive(int fps);
int BlurFrameCapNow();

namespace blur {

// banjo-nx (2026-11-19): a game's own Settings rows (game_menu.h, SetGameMenuRows).
static GameMenuRowsHook g_game_rows = nullptr;
void SetGameMenuRows(GameMenuRowsHook hook) { g_game_rows = hook; }
static GameMenuCommandHook g_game_command = nullptr;
void SetGameMenuCommand(GameMenuCommandHook hook) { g_game_command = hook; }
static GameMenuLiveTabHook g_game_tab = nullptr, g_game_extra = nullptr;
static GameMenuTab g_game_main_tab, g_game_extra_tab;
static GameMenuTab& LiveTabState(int tab) { return tab == 0 ? g_game_main_tab : g_game_extra_tab; }
void SetGameMenuTab(GameMenuLiveTabHook hook) { g_game_tab = hook; }
void SetGameMenuExtraTab(GameMenuLiveTabHook hook) { g_game_extra = hook; }
static GameMenuGlyphsHook g_game_glyphs = nullptr;
void SetGameMenuGlyphs(GameMenuGlyphsHook hook) { g_game_glyphs = hook; }
static GameMenuDialog* g_dialog = nullptr;
void OpenGameMenuExtraTab() {
  if (g_dialog) g_dialog->OpenExtraTab();
}

namespace {

// ---- Fonts ----------------------------------------------------------------------------------------------------------

ImFont* g_font_small = nullptr;       // for a 720-line display
ImFont* g_font_large = nullptr;       // for a 1080-line one
ImFont* g_font_small_text = nullptr;  // their smaller text (help, descriptions, the footer): baked at its own size, as
ImFont* g_font_large_text = nullptr;  // the Switch's drawer has a fixed atlas (another size would be scaled, blurred)

// Only a font of this context's atlas (the PC draws the app's dialogs with Renut's own ImGui context).
ImFont* InAtlas(const ImGuiIO& io, ImFont* font) {
  return font && io.Fonts && io.Fonts->Fonts.contains(font) ? font : nullptr;
}
ImFont* MenuFont(const ImGuiIO& io) { return InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large : g_font_small); }
// The sizes the fonts are drawn at (the bakes' own, but for Japanese and Chinese, baked at the 720-line sizes only).
float g_size_main[2] = {22.0f, 33.0f};
float g_size_text[2] = {18.0f, 27.0f};
bool g_cjk_sizes_once = false;
float MenuFontSize(const ImGuiIO& io) { return g_size_main[io.DisplaySize.y > 900.0f ? 1 : 0]; }

// The smaller text's font and size this frame (OnDraw sets them): its own font, else the current one at 0.8.
ImFont* g_text_font = nullptr;
float g_text_size = 0.0f;
void PickTextFont(const ImGuiIO& io) {
  ImFont* own = InAtlas(io, io.DisplaySize.y > 900.0f ? g_font_large_text : g_font_small_text);
  g_text_font = own ? own : ImGui::GetFont();
  g_text_size = own ? g_size_text[io.DisplaySize.y > 900.0f ? 1 : 0] : ImGui::GetFontSize() * 0.8f;
}
ImVec2 TextSize(const char* text, float wrap = 0.0f) {
  return g_text_font->CalcTextSizeA(g_text_size, FLT_MAX, wrap, text);
}

// ---- The menu's language ----

int g_lang = 0;  // kMenuTextTable's row in use

const char* Tr(int id) {
  const char* s = kMenuTextTable[g_lang][id];
  return s ? s : kMenuTextTable[0][id];
}
std::string TrS(int id, const char* a) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a);
  return b;
}
std::string TrD(int id, int a) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a);
  return b;
}
std::string TrSD(int id, const char* a, int d) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a, d);
  return b;
}
std::string TrDD(int id, int a, int d) {
  char b[640];
  std::snprintf(b, sizeof(b), Tr(id), a, d);
  return b;
}

// XLanguage (1 English ... 12 Russian) to the table's row.
int RowOfXLanguage(uint32_t x) {
  static const int kRows[] = {0, 0, 8, 2, 1, 4, 3, 9, 11, 7, 10, 5, 6};
  return x < std::size(kRows) ? kRows[x] : 0;
}

// The Switch button names the file writes, as the menu shows them.
std::string ButtonName(const std::string& raw) {
  static constexpr struct {
    char raw[8], shown[4];
    int id;  // the table's, where 'shown' is empty
  } kNames[] = {{"PLUS", "+", 0},         {"MINUS", "-", 0},         {"LSTICK", "", C_LSTICK}, {"RSTICK", "", C_RSTICK},
                {"UP", "", C_DPAD_UP},    {"DOWN", "", C_DPAD_DOWN}, {"LEFT", "", C_DPAD_LEFT}, {"RIGHT", "", C_DPAD_RIGHT},
                {"NONE", "", C_NONE}};
  for (const auto& n : kNames)
    if (raw == n.raw)
      return n.shown[0] ? n.shown : Tr(n.id);
  return raw;
}

// ---- Colours: green and black ---------------------------------------------------------------------------------------

const ImVec4 kBlack(0.012f, 0.020f, 0.014f, 0.97f);
const ImVec4 kText(0.880f, 1.000f, 0.900f, 1.00f);
const ImVec4 kTextDim(0.500f, 0.660f, 0.540f, 1.00f);
const ImVec4 kWarn(1.000f, 0.720f, 0.180f, 1.00f);  // the four-core option's warning, and its Off

// blur-nx (2026-11-18, the user: "add a colour change option for the menu UI yellow, red, green, blue, purple, pink,
// orange, white, and rainbow ... the current green should be default"): menu_color. The accent and its shades, set at
// every frame (Rainbow turns through the hues every 12 s); Green is the first menu's colours exactly.
ImVec4 kAccent(0.200f, 0.930f, 0.420f, 1.00f);
ImVec4 kAccentDim(0.090f, 0.420f, 0.190f, 1.00f);
ImVec4 kAccentDark(0.050f, 0.230f, 0.105f, 1.00f);
ImVec4 kPanel(0.030f, 0.060f, 0.038f, 1.00f);
ImVec4 kPending(0.780f, 0.960f, 0.350f, 1.00f);  // a * setting's value for the next start
bool g_rainbow = false;
float g_rainbow_hue = 0.0f;

ImVec4 Hue(float h, float s = 0.72f, float v = 0.97f) {
  ImVec4 c(0, 0, 0, 1);
  ImGui::ColorConvertHSVtoRGB(h - std::floor(h), s, v, c.x, c.y, c.z);
  return c;
}

void SetTheme(const std::string& name, double time) {
  struct Named {
    const char* name;
    float r, g, b;
  };
  static const Named kNamed[] = {
      {"Yellow", 0.98f, 0.86f, 0.20f}, {"Red", 0.96f, 0.27f, 0.25f},    {"Blue", 0.27f, 0.56f, 1.00f},
      {"Purple", 0.67f, 0.42f, 1.00f}, {"Pink", 1.00f, 0.44f, 0.76f},   {"Orange", 1.00f, 0.58f, 0.17f},
      {"White", 0.93f, 0.93f, 0.93f},
  };
  g_rainbow = rex::string::compare_case(name.c_str(), "Rainbow") == 0;
  ImVec4 a(0.200f, 0.930f, 0.420f, 1.0f);
  bool green = !g_rainbow;
  if (g_rainbow) {
    g_rainbow_hue = float(std::fmod(time / 12.0, 1.0));
    a = Hue(g_rainbow_hue);
  } else {
    for (const Named& n : kNamed)
      if (rex::string::compare_case(name.c_str(), n.name) == 0) {
        a = ImVec4(n.r, n.g, n.b, 1.0f);
        green = false;
      }
  }
  if (green) {  // the default: the first menu's own colours
    kAccent = ImVec4(0.200f, 0.930f, 0.420f, 1.00f);
    kAccentDim = ImVec4(0.090f, 0.420f, 0.190f, 1.00f);
    kAccentDark = ImVec4(0.050f, 0.230f, 0.105f, 1.00f);
    kPanel = ImVec4(0.030f, 0.060f, 0.038f, 1.00f);
    kPending = ImVec4(0.780f, 0.960f, 0.350f, 1.00f);
    return;
  }
  auto scale = [&](float f, float base) { return ImVec4(a.x * f + base, a.y * f + base, a.z * f + base, 1.0f); };
  kAccent = a;
  kAccentDim = scale(0.45f, 0.0f);
  kAccentDark = scale(0.24f, 0.0f);
  kPanel = scale(0.06f, 0.015f);
  kPending = ImVec4(a.x * 0.5f + 0.5f, a.y * 0.5f + 0.5f, a.z * 0.5f + 0.38f, 1.0f);  // lighter
}

ImU32 U32(const ImVec4& c, float alpha = 1.0f) { return ImGui::GetColorU32(ImVec4(c.x, c.y, c.z, c.w * alpha)); }

// Port 180: the window's black at menu_background_opacity (0-100 %; 80 by default, kBlack's own alpha was 0.97).
ImVec4 BackgroundBlack() {
  const int percent = std::clamp(int(REXCVAR_GET(menu_background_opacity)), 0, 100);
  return ImVec4(kBlack.x, kBlack.y, kBlack.z, float(percent) / 100.0f);
}

// ---- The player's file, key by key ----------------------------------------------------------------------------------

struct FileEdit {
  std::string key;
  bool remove = false;
  std::string toml;
};

std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t");
  size_t b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool LineIsKey(const std::string& line, const std::string& key) {
  const std::string t = Trim(line);
  if (t.size() <= key.size() || t.compare(0, key.size(), key) != 0)
    return false;
  size_t i = key.size();
  while (i < t.size() && (t[i] == ' ' || t[i] == '\t'))
    ++i;
  return i < t.size() && t[i] == '=';
}

bool IsTableLine(const std::string& line, std::string* name) {
  const std::string t = Trim(line);
  if (t.size() < 3 || t.front() != '[' || t.back() != ']')
    return false;
  if (name)
    *name = t.substr(1, t.size() - 2);
  return true;
}

// Each key set (its line replaced, or added at the end of its part) or removed; the rest of the file as it was. A map key
// (input_p1_a) goes in its table ([input_p1] a = ...) when the file has that table, as the shipped files did.
[[gnu::cold]] bool UpdateConfigFile(const std::filesystem::path& path, const std::vector<FileEdit>& edits) {
  std::string text;
  {
    std::ifstream in(path, std::ios::binary);
    if (in)
      text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    std::error_code ec;
    if ((!in || in.bad()) && std::filesystem::exists(path, ec))
      return false;  // port 1574: there, but not readable now: writing the edits alone would lose every other key
  }
  const bool crlf = text.find("\r\n") != std::string::npos;
  std::vector<std::string> lines;
  {
    size_t start = 0;
    while (start < text.size()) {
      size_t end = text.find('\n', start);
      if (end == std::string::npos)
        end = text.size();
      std::string line = text.substr(start, end - start);
      if (!line.empty() && line.back() == '\r')
        line.pop_back();
      lines.push_back(std::move(line));
      start = end + 1;
    }
  }
  for (const FileEdit& e : edits) {
    std::string table, sub = e.key;
    if (e.key.rfind("input_p", 0) == 0 && e.key.size() > 9 && e.key[8] == '_') {
      const std::string want = e.key.substr(0, 8);
      for (const std::string& l : lines) {
        std::string name;
        if (IsTableLine(l, &name) && name == want) {
          table = want;
          sub = e.key.substr(9);
          break;
        }
      }
    }
    // The part: the top (before the first table), or the table's lines.
    size_t begin = 0, end = lines.size();
    if (table.empty()) {
      for (size_t i = 0; i < lines.size(); ++i)
        if (IsTableLine(lines[i], nullptr)) {
          end = i;
          break;
        }
    } else {
      for (size_t i = 0; i < lines.size(); ++i) {
        std::string name;
        if (IsTableLine(lines[i], &name) && name == table) {
          begin = i + 1;
          end = lines.size();
          for (size_t j = begin; j < lines.size(); ++j)
            if (IsTableLine(lines[j], nullptr)) {
              end = j;
              break;
            }
          break;
        }
      }
    }
    bool found = false;
    for (size_t i = begin; i < end; ++i) {
      if (!LineIsKey(lines[i], sub))
        continue;
      found = true;
      if (e.remove)
        lines.erase(lines.begin() + long(i));
      else
        lines[i] = sub + " = " + e.toml;
      break;
    }
    if (!found && !e.remove) {
      size_t at = end;
      while (at > begin && Trim(lines[at - 1]).empty())
        --at;
      lines.insert(lines.begin() + long(at), sub + " = " + e.toml);
    }
  }
  std::string out;
  for (const std::string& l : lines) {
    out += l;
    out += crlf ? "\r\n" : "\n";
  }
  // Port 1574 (2026-12-27): by way of the achievements' writer (port 1297). Here a full card was not noticed when the file closed, and
  // the player's file was deleted before the new one had its name: either could cost every setting.
  return rex::system::WriteTextFileByTmp(path, out, "[game menu] settings");
}

// ---- The settings ---------------------------------------------------------------------------------------------------

using Setting = GameMenuDialog::Setting;
using Choice = GameMenuDialog::Choice;

// Port 1449 (host code round, 2026-12-27): a choice as the source writes it is three pointers, and one function makes the row's strings
// of them. Each was three std::strings built, copied and destroyed at its own place: 33 KB in MakeSettings alone.
struct ChoiceText {
  const char *label, *raw, *toml;  // toml null: 'raw' in quotes
};
constexpr ChoiceText C(const char* label, const char* raw, const char* toml) { return {label, raw, toml}; }
constexpr ChoiceText Q(const char* label, const char* raw) { return {label, raw, nullptr}; }  // a string key: quoted in the file
// A choice with a made text (a number).
[[gnu::noinline]] Choice Made(const std::string& label, const std::string& raw, bool quoted) {
  return {label, raw, quoted ? "\"" + raw + "\"" : raw};
}
Choice Made(const ChoiceText& c) {
  Choice made = Made(c.label, c.raw, !c.toml);
  if (c.toml)
    made.toml = c.toml;
  return made;
}
// A row's choices: the source's, or a list made before (taken).
struct RowChoices {
  const ChoiceText* text = nullptr;
  size_t count = 0;
  std::vector<Choice>* made = nullptr;
  RowChoices(std::initializer_list<ChoiceText> list) : text(list.begin()), count(list.size()) {}
  template <size_t N>
  RowChoices(const std::array<ChoiceText, N>& list) : text(list.data()), count(N) {}
  RowChoices(std::vector<Choice>&& list) : made(&list) {}
};
[[gnu::noinline]] Setting& PutRow(std::vector<Setting>& s, const std::string& label, const std::string& key,
                                  const RowChoices& choices, int def, const std::string& help, bool restart = false,
                                  bool always_in_file = false) {
  Setting& x = s.emplace_back();
  x.label = label;
  x.key = key;
  x.restart = restart;
  if (choices.made)
    x.choices = std::move(*choices.made);
  else
    for (size_t i = 0; i < choices.count; ++i)
      x.choices.push_back(Made(choices.text[i]));
  x.default_choice = def;
  x.help = help;
  x.always_in_file = always_in_file;
  return x;
}

// Port 540 (pgr3-nx's menu rows, 12 languages): the mode in a split row's label, and the right-stick throttle row.
struct ModeText {
  const char *handheld, *docked;
};
inline const ModeText kModeText[blur::kMenuLanguages] = {
    {"handheld", "TV"},          {"portable", "TV"},        {"Handheld", "TV"},        {"portatile", "TV"},
    {"portátil", "TV"},          {"przenośny", "TV"},       {"портативный", "ТВ"},     {"portátil", "TV"},
    {"携帯モード", "TVモード"}, {"휴대 모드", "TV 모드"}, {"掌机模式", "电视模式"}, {"掌機模式", "TV模式"},
};

// Port 1974 (the user, 2026-12-28: "can you add an option for 8xMSAA please"): after the MSAA row's help, in the menu's languages.
inline const char *const kMsaa8Help[blur::kMenuLanguages] = {
    " 8x: smoother than the original console, the heaviest for the GPU.",
    " 8x : plus lisse que la console d'origine, le plus lourd pour le GPU.",
    " 8x: glatter als auf der Originalkonsole, am schwersten für die GPU.",
    " 8x: più liscio della console originale, il più pesante per la GPU.",
    " 8x: más suave que la consola original, lo más pesado para la GPU.",
    " 8x: gładziej niż na oryginalnej konsoli, najbardziej obciąża GPU.",
    " 8x: глаже, чем на исходной консоли, самая большая нагрузка на GPU.",
    " 8x: mais suave que o console original, o mais pesado para a GPU.",
    " 8x：元のゲーム機より滑らかですが、GPUの負荷が最も高くなります。",
    " 8x: 원래 콘솔보다 부드럽지만 GPU 부담이 가장 큽니다.",
    " 8x：比原主机更平滑，对 GPU 的负担最大。",
    " 8x：比原主機更平滑，對 GPU 的負擔最大。",
};

struct ThrottleText {
  const char *label, *help;
};
inline const ThrottleText kThrottleText[blur::kMenuLanguages] = {
    {"Right stick throttle",
     "Push the right stick right to accelerate: all the way is full throttle, halfway is half. The right stick no "
     "longer moves the camera; ZR still accelerates fully."},
    {"Accélérateur au stick droit",
     "Poussez le stick droit vers la droite pour accélérer : à fond, plein gaz ; à mi-course, la moitié. Le stick droit "
     "ne déplace plus la caméra ; ZR accélère toujours à fond."},
    {"Gas mit dem rechten Stick",
     "Rechten Stick nach rechts drücken, um Gas zu geben: ganz ausgelenkt ist Vollgas, halb ist halbes Gas. Der rechte "
     "Stick bewegt die Kamera nicht mehr; ZR gibt weiterhin Vollgas."},
    {"Acceleratore sulla levetta destra",
     "Spingi la levetta destra verso destra per accelerare: fino in fondo è il massimo, a metà è metà. La levetta destra "
     "non muove più la telecamera; ZR accelera ancora al massimo."},
    {"Acelerador en el stick derecho",
     "Empuja el stick derecho hacia la derecha para acelerar: a fondo es aceleración máxima; a medias, la mitad. El "
     "stick derecho ya no mueve la cámara; ZR sigue acelerando al máximo."},
    {"Gaz na prawej gałce",
     "Przechyl prawą gałkę w prawo, aby przyspieszać: do końca to pełny gaz, do połowy – połowa. Prawa gałka nie porusza "
     "już kamerą; ZR nadal daje pełny gaz."},
    {"Газ правым стиком",
     "Отклоните правый стик вправо для газа: до упора — полный газ, наполовину — половина. Правый стик больше не "
     "управляет камерой; ZR по-прежнему даёт полный газ."},
    {"Acelerador no analógico direito",
     "Empurre o analógico direito para a direita para acelerar: até ao fim é aceleração máxima, a meio é metade. O "
     "analógico direito deixa de mover a câmara; ZR continua a acelerar ao máximo."},
    {"右スティックでアクセル",
     "右スティックを右に倒すとアクセル：最後まで倒すと全開、半分で半分。右スティックでカメラは動かなくなります。ZRは引き続き全開です。"},
    {"오른쪽 스틱 가속",
     "오른쪽 스틱을 오른쪽으로 밀면 가속: 끝까지 밀면 최대, 절반이면 절반. 오른쪽 스틱으로 카메라를 움직일 수 없게 됩니다. ZR은 계속 "
     "최대 가속입니다."},
    {"右摇杆油门", "向右推右摇杆加速：推到底为全油门，推一半为一半油门。右摇杆不再控制镜头；ZR 仍为全油门。"},
    {"右搖桿油門", "向右推右搖桿加速：推到底為全油門，推一半為一半油門。右搖桿不再控制鏡頭；ZR 仍為全油門。"},
};

// Port 2006 (renut_lsfg_mode 4): the choice, and what is said of it after the row's help.
struct LsfgDynamicText {
  const char *label, *help;
};
inline const LsfgDynamicText kLsfgDynamicText[blur::kMenuLanguages] = {
    {"Dynamic", " Dynamic: the game at 30 at most, and as many pictures between as fill 60, also when it runs slower."},
    {"Dynamique", " Dynamique : le jeu à 30 au plus, et autant d'images entre elles qu'il en faut pour 60, même s'il est plus lent."},
    {"Dynamisch", " Dynamisch: das Spiel mit höchstens 30, dazwischen so viele Bilder, dass es 60 werden, auch wenn es langsamer läuft."},
    {"Dinamica", " Dinamica: il gioco a 30 al massimo e tanti fotogrammi in mezzo quanti ne servono per arrivare a 60, anche se rallenta."},
    {"Dinámico", " Dinámico: el juego a 30 como máximo y tantos fotogramas entre ellos como hagan falta para 60, aunque vaya más lento."},
    {"Dynamiczne", " Dynamiczne: gra najwyżej 30, a między klatkami tyle obrazów, by było 60, także gdy gra zwalnia."},
    {"Динамично", " Динамично: игра не быстрее 30, а между кадрами столько сгенерированных, чтобы вышло 60, даже если игра медленнее."},
    {"Dinâmico", " Dinâmico: o jogo a 30 no máximo e tantos fotogramas entre eles quantos cheguem a 60, mesmo quando abranda."},
    {"ダイナミック", " ダイナミック：ゲームは最大30。遅くなっても、画面が60になるだけの生成フレームを間に入れます。"},
    {"동적", " 동적: 게임은 최대 30이며, 더 느려져도 화면이 60이 되도록 사이에 생성 프레임을 넣습니다."},
    {"动态", " 动态：游戏最高 30 帧，即使更慢，也会在其间插入足够的生成帧使屏幕达到 60。"},
    {"動態", " 動態：遊戲最高 30 幀，即使更慢，也會在其間插入足夠的生成幀使螢幕達到 60。"},
};

// The user (2026-12-17): "Give an option in the in-game menu to edit the LFSG flow scale, and the resolution of the
// generated frame for both handheld and docked invidually spereately": the three rows' text (renut_lsfg_flow,
// renut_lsfg_height_handheld / _docked), in the menu's twelve languages.
struct LsfgRowsText {
  const char *flow, *flow_help, *full, *half, *quarter, *size, *size_help;
};
inline const LsfgRowsText kLsfgRowsText[blur::kMenuLanguages] = {
    {"LSFG motion detail",
     "How finely frame generation follows motion (its flow scale). Quarter: the lightest, the default. Half and Full "
     "follow small and fast things better and cost more GPU work.",
     "Full", "Half", "Quarter", "LSFG frame size",
     "The size frame generation works at in this console mode. Smaller is less GPU work and a softer generated frame "
     "(it is scaled up to the screen); the real frames are not changed. Never above the screen's own size."},
    {"Détail du mouvement LSFG",
     "Finesse avec laquelle la génération d'images suit le mouvement (son échelle de flux). Quart : le plus léger, par "
     "défaut. Moitié et Complet suivent mieux les objets petits ou rapides et demandent plus de travail au GPU.",
     "Complet", "Moitié", "Quart", "Taille d'image LSFG",
     "Taille à laquelle la génération d'images travaille dans ce mode de la console. Plus petit : moins de travail pour "
     "le GPU et une image générée plus douce (elle est agrandie à l'écran) ; les images réelles ne changent pas. Jamais "
     "au-dessus de la taille de l'écran."},
    {"LSFG-Bewegungsdetail",
     "Wie fein die Zwischenbildberechnung Bewegung verfolgt (ihre Fluss-Skalierung). Viertel: am leichtesten, die "
     "Voreinstellung. Halb und Voll folgen kleinen und schnellen Objekten besser und kosten mehr GPU-Arbeit.",
     "Voll", "Halb", "Viertel", "LSFG-Bildgröße",
     "Die Größe, mit der die Zwischenbildberechnung in diesem Konsolenmodus arbeitet. Kleiner bedeutet weniger "
     "GPU-Arbeit und ein weicheres erzeugtes Bild (es wird auf den Bildschirm hochskaliert); die echten Bilder bleiben "
     "unverändert. Nie größer als der Bildschirm."},
    {"Dettaglio del movimento LSFG",
     "Con quale finezza la generazione di fotogrammi segue il movimento (la sua scala di flusso). Un quarto: la più "
     "leggera, predefinita. Metà e Completa seguono meglio gli oggetti piccoli e veloci e richiedono più lavoro alla "
     "GPU.",
     "Completa", "Metà", "Un quarto", "Dimensione fotogramma LSFG",
     "La dimensione a cui lavora la generazione di fotogrammi in questa modalità della console. Più piccola: meno lavoro "
     "per la GPU e un fotogramma generato più morbido (viene ingrandito allo schermo); i fotogrammi reali non cambiano. "
     "Mai oltre la dimensione dello schermo."},
    {"Detalle de movimiento LSFG",
     "Con qué finura la generación de fotogramas sigue el movimiento (su escala de flujo). Un cuarto: la más ligera, por "
     "defecto. Mitad y Completa siguen mejor los objetos pequeños y rápidos y exigen más trabajo a la GPU.",
     "Completa", "Mitad", "Un cuarto", "Tamaño de fotograma LSFG",
     "El tamaño al que trabaja la generación de fotogramas en este modo de la consola. Más pequeño: menos trabajo para "
     "la GPU y un fotograma generado más suave (se amplía a la pantalla); los fotogramas reales no cambian. Nunca por "
     "encima del tamaño de la pantalla."},
    {"Szczegółowość ruchu LSFG",
     "Jak dokładnie generowanie klatek śledzi ruch (skala przepływu). Ćwierć: najlżejsza, domyślna. Połowa i Pełna "
     "lepiej śledzą małe i szybkie obiekty i wymagają więcej pracy GPU.",
     "Pełna", "Połowa", "Ćwierć", "Rozmiar klatki LSFG",
     "Rozmiar, w jakim działa generowanie klatek w tym trybie konsoli. Mniejszy: mniej pracy GPU i bardziej miękka "
     "wygenerowana klatka (jest skalowana do ekranu); prawdziwe klatki się nie zmieniają. Nigdy powyżej rozmiaru "
     "ekranu."},
    {"Детализация движения LSFG",
     "Насколько точно генерация кадров отслеживает движение (масштаб потока). Четверть: самый лёгкий вариант, по "
     "умолчанию. Половина и Полная лучше отслеживают мелкие и быстрые объекты и требуют больше работы GPU.",
     "Полная", "Половина", "Четверть", "Размер кадра LSFG",
     "Размер, в котором работает генерация кадров в этом режиме консоли. Меньше — меньше работы GPU и более мягкий "
     "сгенерированный кадр (он растягивается до экрана); настоящие кадры не меняются. Не больше размера экрана."},
    {"Detalhe de movimento LSFG",
     "Com que finura a geração de fotogramas segue o movimento (a sua escala de fluxo). Um quarto: a mais leve, "
     "predefinida. Metade e Completa seguem melhor os objetos pequenos e rápidos e exigem mais trabalho da GPU.",
     "Completa", "Metade", "Um quarto", "Tamanho do fotograma LSFG",
     "O tamanho a que a geração de fotogramas trabalha neste modo da consola. Mais pequeno: menos trabalho da GPU e um "
     "fotograma gerado mais suave (é ampliado para o ecrã); os fotogramas reais não mudam. Nunca acima do tamanho do "
     "ecrã."},
    {"LSFG 動きの細かさ",
     "フレーム生成が動きを追う細かさ（フロースケール）です。1/4：最も軽く、初期設定です。1/2 とフルは小さく速い物をよりよく追いますが、GPUの負荷が増えます。",
     "フル", "1/2", "1/4", "LSFG フレームサイズ",
     "この本体モードでフレーム生成が動作するサイズです。小さいほどGPUの負荷が減り、生成フレームはやわらかくなります（画面サイズに拡大されます）。実際のフレームは変わりません。画面のサイズを超えることはありません。"},
    {"LSFG 움직임 세밀도",
     "프레임 생성이 움직임을 얼마나 세밀하게 따라가는지(플로 스케일)입니다. 1/4: 가장 가볍고 기본값입니다. 1/2과 전체는 작고 빠른 물체를 더 잘 따라가지만 GPU "
     "작업이 늘어납니다.",
     "전체", "1/2", "1/4", "LSFG 프레임 크기",
     "이 본체 모드에서 프레임 생성이 작동하는 크기입니다. 작을수록 GPU 작업이 줄고 생성된 프레임이 더 부드러워집니다(화면 크기로 확대됨). 실제 프레임은 바뀌지 "
     "않습니다. 화면 크기를 넘지 않습니다."},
    {"LSFG 运动细节",
     "帧生成跟踪运动的精细程度（其光流比例）。四分之一：最轻，默认。二分之一和完整能更好地跟踪小而快的物体，但需要更多 GPU 工作。",
     "完整", "二分之一", "四分之一", "LSFG 帧尺寸",
     "在此主机模式下帧生成工作的尺寸。越小 GPU 工作越少，生成的帧越柔和（会放大到屏幕）；真实帧不变。不会超过屏幕本身的尺寸。"},
    {"LSFG 動態細節",
     "畫格生成追蹤動態的精細程度（其光流比例）。四分之一：最輕，預設。二分之一和完整能更好地追蹤小而快的物體，但需要更多 GPU 工作。",
     "完整", "二分之一", "四分之一", "LSFG 畫格尺寸",
     "在此主機模式下畫格生成運作的尺寸。越小 GPU 工作越少，生成的畫格越柔和（會放大到螢幕）；真實畫格不變。不會超過螢幕本身的尺寸。"},
};

// Asks LSFG to make its shader cache if it has none (lsfg_present.cpp's PrepareOnConsole; not built: nothing).
void LsfgPrepare(bool asked) {
  if (const auto prepare = renut::gpu::lsfg_status::g_prepare.load(std::memory_order_acquire))
    prepare(asked);
}

// A row as two, one per console mode (the keys msaa_level_handheld / _docked, banjo_renut_smaa_handheld / _docked): each
// its own value, both with the single row's default (the per-mode keys' defaults are the single keys'). Only when the
// per-mode keys rule (banjo_renut_tuning.cpp: not for a config that sets only the single key, where the single row
// stays and its writes are the ones read) and both keys exist in this build.
[[gnu::cold]] void SplitRow(std::vector<Setting>& s, const std::string& key, bool per_mode, const ModeText& mode) {
  if (!per_mode || !rex::cvar::GetFlagInfo(key + "_handheld") || !rex::cvar::GetFlagInfo(key + "_docked"))
    return;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i].key != key)
      continue;
    s.insert(s.begin() + long(i), Setting(s[i]));
    for (const bool docked : {false, true}) {
      Setting& x = s[i + docked];
      x.key += docked ? "_docked" : "_handheld";
      ((x.label += " (") += docked ? mode.docked : mode.handheld) += ")";
    }
    return;
  }
}

[[gnu::cold]] std::vector<Setting> MakeSettings(const std::string& file) {
  std::vector<Setting> s;
  auto add = [&](int label, const char* key, bool restart, const RowChoices& choices, int def, const std::string& help,
                 bool always_in_file = true) {
    // renut-ultimate (2026-11-19, port 189; sasrt-nx's): no row for a key this build does not define (Katamari's
    // frame_cap in a port that took app/src/katamari_keys.cpp out; four_core_mode and the Joy-Con keys off the Switch),
    // so a port needs no edit here. The file keeps any such line as it is.
    if (!rex::cvar::GetFlagInfo(key))
      return;
    PutRow(s, Tr(label), key, choices, def, help, restart, always_in_file);
  };
  const std::array on_off_list{C(Tr(C_ON), "true", "true"), C(Tr(C_OFF), "false", "false")};
  auto on_off = [&]() -> const auto& { return on_off_list; };
  // The languages by their own names (the file's value in English).
  std::array<ChoiceText, kMenuLanguages + 1> languages{Q(Tr(C_SYSTEM), "System")};
  for (int i = 0; i < kMenuLanguages; ++i)
    languages[size_t(i) + 1] = Q(kMenuLanguageNames[i], kMenuLanguageKeys[i]);
  add(T_LANGUAGE, "language", true, languages, 0, Tr(H_LANGUAGE));
  // pgr3-nx (2026-12-01): "Game" first, the default: the game's own presentation interval (katamari_keys.cpp).
  // pgr4-nx (2026-12-11, the user: "make sure you can change the frame cap in increments of 5 from 30 to 60 please in
  // the user menu"): 30 to 60 in steps of 5 (katamari_keys.cpp's limiter paces any rate).
  {
    std::vector<Choice> caps{Made(Q("Game", "Game"))};
    for (int fps = 30; fps <= 60; fps += 5)
      caps.push_back(Made(std::to_string(fps) + " fps", std::to_string(fps), true));
    caps.push_back(Made(Q(Tr(C_OFF), "Off")));
    add(T_FRAMERATE, "frame_cap", false, std::move(caps), 0, Tr(H_FRAMERATE));
  }
  add(T_HANDHELD, "banjo_renut_render_height_handheld", false,
      {C("960x540", "540", "540"), C("1024x576", "576", "576"), C("1088x612", "612", "612"),
       C("1152x648", "648", "648"), C("1216x684", "684", "684"), C("1280x720", "720", "720"),
       // Port 1981 (the user, 2026-12-28: "doesn't just setting render resolution to 1080p do supersampling anyway? in handheld at least"):
       // above the console's own 720 lines the picture is made smaller for the screen.
       C("1600x900 (SSAA)", "900", "900"), C("1920x1080 (SSAA)", "1080", "1080")},
      5, Tr(H_HANDHELD));
  // rr6-nx (2026-11-22, the user: "a separate toggle for handheld and docked dynamic resolution"): each mode's switch
  // under its fixed resolution; the help says its range (banjo_renut_dynamic_*_low / _high, as set).
  const auto lines = [](const char *key) { return std::atoi(rex::cvar::GetFlagByName(key).c_str()); };
  add(T_DYN_HANDHELD, "banjo_renut_dynamic_resolution_handheld", false, on_off(), 1,
      TrDD(H_DYN_HANDHELD, lines("banjo_renut_dynamic_handheld_low"), lines("banjo_renut_dynamic_handheld_high")));
  add(T_DOCKED, "banjo_renut_render_height_docked", false,
      {C("1280x720", "720", "720"), C("1408x792", "792", "792"), C("1536x864", "864", "864"),
       C("1600x900", "900", "900"), C("1664x936", "936", "936"), C("1728x972", "972", "972"),
       C("1792x1008", "1008", "1008"), C("1920x1080", "1080", "1080")},
      5, Tr(H_DOCKED));
  add(T_DYN_DOCKED, "banjo_renut_dynamic_resolution_docked", false, on_off(), 0,
      TrDD(H_DYN_DOCKED, lines("banjo_renut_dynamic_docked_low"), lines("banjo_renut_dynamic_docked_high")));
  // ssasr-nx (2026-11-28, the user: "could we also add an option in the games config in game menu to adjust the gamma
  // or something like that because it's so bright"): ssasr_brightness (present.cpp), -5 darker to +3 brighter, live.
  // Only where the key is defined (the add above skips it elsewhere).
  {
    std::vector<Choice> steps;
    for (int b = -5; b <= 3; ++b)
      steps.push_back(Made((b > 0 ? "+" : "") + std::to_string(b), std::to_string(b), false));
    add(T_BRIGHTNESS, "ssasr_brightness", false, std::move(steps), 5, Tr(H_BRIGHTNESS));  // 0
  }
  add(T_RUMBLE, "input_rumble", false, on_off(), 0, Tr(H_RUMBLE), /*always_in_file=*/false);
  // Port 1570 (the user, 2026-12-27): how strong, live, with a short buzz (Apply); in the file only when changed.
  if (rex::cvar::GetFlagInfo(kRumbleStrengthKey)) {
    const RumbleText& rt = kRumbleText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];
    std::vector<Choice> strengths;
    for (int i = 0; i < kRumbleChoices; ++i)
      strengths.push_back(Made(std::to_string(i * kRumbleStep) + " %", std::to_string(i * kRumbleStep), false));
    PutRow(s, rt.label, kRumbleStrengthKey, std::move(strengths), kRumbleChoices - 1, rt.help).no_wrap = true;
  }
  // pgr4-nx (2026-12-11, the user: "instead of SMAA handheld/docked it will say Handheld anti-aliasing with No SMAA or
  // FXAA as an option", "also in the ingame config let users choose between a Bilinear upscale like we have now or
  // FSR1"): each console mode's anti-aliasing (renut_aa_handheld / _docked: Off, SMAA, or FXAA, the cheaper one), and the
  // upscale of an internal resolution below the display's (banjo_renut_upscale_filter: bilinear 0, FSR 1 2; the user:
  // "In the menu give option for FSR Full which is current implementation and FSR Lite which will lack RCAS": FSR Lite
  // 5, EASU alone). SMAA by
  // default (the base's banjo_renut_smaa); a build without the keys keeps the SMAA row.
  if (rex::cvar::GetFlagInfo("renut_aa_handheld") && rex::cvar::GetFlagInfo("renut_aa_docked")) {
    // Port 1866 (the user, 2026-12-28): TAA too, and what adjusts it: live, in the file only when changed.
    const bool taa = rex::cvar::GetFlagInfo("renut_taa_frames") != nullptr;
    const bool cmaa2 = rex::cvar::GetFlagInfo("renut_cmaa2") != nullptr;  // port 2060
    const auto aa = [&] {
      std::vector<Choice> c{Made(Q(Tr(C_OFF), "Off")), Made(Q("SMAA", "SMAA")), Made(Q("FXAA", "FXAA"))};
      if (cmaa2)
        c.push_back(Made(Q("CMAA2", "CMAA2")));
      if (taa)
        c.push_back(Made(Q("TAA", "TAA")));
      return c;
    };
    const TaaText& tt = kTaaText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];
    const char* const cmaa2_text = kCmaa2Text[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];
    add(T_AA_HANDHELD, "renut_aa_handheld", false, aa(), 1, std::string(Tr(H_AA_HANDHELD)) + (cmaa2 ? cmaa2_text : "") + (taa ? tt.choice : ""));
    add(T_AA_DOCKED, "renut_aa_docked", false, aa(), 1, std::string(Tr(H_AA_DOCKED)) + (cmaa2 ? cmaa2_text : "") + (taa ? tt.choice : ""));
    if (taa) {
      std::vector<Choice> frames;
      for (int n : {2, 4, 6, 8, 12, 16, 24, 32})
        frames.push_back(Made(std::to_string(n), std::to_string(n), false));
      PutRow(s, tt.frames, "renut_taa_frames", std::move(frames), 3, tt.frames_help).no_wrap = true;
      const auto per_cent = [&](const char* label, const char* key, int def, const char* help) {
        std::vector<Choice> steps;
        for (int p = 0; p <= 100; p += 10)
          steps.push_back(Made(std::to_string(p) + " %", std::to_string(p), false));
        PutRow(s, label, key, std::move(steps), def / 10, help).no_wrap = true;
      };
      per_cent(tt.motion, "renut_taa_motion", 80, tt.motion_help);
      per_cent(tt.ghosts, "renut_taa_ghost_removal", 70, tt.ghosts_help);
      per_cent(tt.flicker, "renut_taa_flicker", 50, tt.flicker_help);
      per_cent(tt.sharpness, "renut_taa_sharpness", 40, tt.sharpness_help);
      per_cent(tt.shift, "renut_taa_jitter", 100, tt.shift_help);
      PutRow(s, tt.objects, "renut_taa_objects", on_off(), 0, tt.objects_help);
    }
    add(T_UPSCALE, "banjo_renut_upscale_filter", false,
        {C("Nearest", "3", "3"), C("Bilinear", "0", "0"), C("FSR Full", "2", "2"), C("FSR Lite", "5", "5"),
         C("MAKO", "6", "6"),       // the user (2026-12-18): MAKO Scaler
         C("FSR 3.1", "7", "7")}, 1,  // port 1343
        Tr(H_UPSCALE));
    // The user (2026-12-18, "add an option to change mako sharpness in the config"; "it doesn't need to be conditional"):
    // renut_mako_sharpness, 0.0 to 1.0 in tenths (MAKO's 0.8 by default), live; in the file only when changed.
    {
      std::vector<Choice> sharp;
      for (int t = 0; t <= 10; ++t) {
        const std::string v = t == 10 ? "1.0" : "0." + std::to_string(t);
        sharp.push_back(Made(v, v, false));
      }
      add(T_MAKO_SHARP, "renut_mako_sharpness", false, std::move(sharp), 8, Tr(H_MAKO_SHARP), false);
    }
  } else {
    add(T_SMAA, "banjo_renut_smaa", false, on_off(), 0, Tr(H_SMAA));
  }
  // pgr4-nx (2026-12-11, the user: "please add this" (blacklight_reswitch's LSFG), "this will be another option in the
  // user menu through button combination"): frame generation (renut_engine/gpu/backend/lsfg_present.cpp; off by
  // default) and its network, both at once; a build without them keeps no rows.
  if (rex::cvar::GetFlagInfo("renut_lsfg_mode") && rex::cvar::GetFlagInfo("renut_lsfg_performance")) {
    const LsfgDynamicText& dt = kLsfgDynamicText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];  // port 2006
    add(T_LSFG, "renut_lsfg_mode", false,
        {C("30 x2", "1", "1"), C("25 x2", "2", "2"), C("20 x2", "3", "3"), C(dt.label, "4", "4"), C(Tr(C_OFF), "0", "0")}, 4,
        std::string(Tr(H_LSFG)) + dt.help);
    add(T_LSFGQ, "renut_lsfg_performance", false,
        {C(Tr(C_LSFG_PERF), "true", "true"), C(Tr(C_LSFG_QUAL), "false", "false")}, 0, Tr(H_LSFGQ));
    // The user (2026-12-17): the flow scale, and the generated frame's size for each console mode on its own
    // (kLsfgRowsText). The defaults are the keys' (quarter; the size renut_lsfg_max_height gives, 1280x720), and a
    // row at its default writes no line, so a file that never had these keys keeps none until a player picks
    // another value. All three are taken when the menu closes (frame generation pauses while it is open, and makes
    // its generator anew for what it finds). Rows only where the build has the keys.
    const int lang = g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0;
    const LsfgRowsText& lt = kLsfgRowsText[lang];
    const ModeText& mode = kModeText[lang];
    const auto row = [&](const std::string& label, const char* key, const RowChoices& choices, int def, const char* help) {
      if (rex::cvar::GetFlagInfo(key))
        PutRow(s, label, key, choices, def, help);  // (not in the file at its default)
    };
    row(lt.flow, "renut_lsfg_flow", {C(lt.full, "1", "1"), C(lt.half, "2", "2"), C(lt.quarter, "4", "4")}, 2, lt.flow_help);
    row(std::string(lt.size) + " (" + mode.handheld + ")", "renut_lsfg_height_handheld",
        {C("640x360", "360", "360"), C("960x540", "540", "540"), C("1280x720", "720", "720")}, 2, lt.size_help);
    row(std::string(lt.size) + " (" + mode.docked + ")", "renut_lsfg_height_docked",
        {C("640x360", "360", "360"), C("960x540", "540", "540"), C("1280x720", "720", "720"),
         C("1920x1080", "1080", "1080")},
        2, lt.size_help);
  }
  // katamari-nx (2026-11-24, the user: "Make sure 4xmsaa is on by default"): Katamari's default is 4x (its toml and
  // built-in settings), so the menu's reset gives 4x there; the base's default stays off (port 118).
#if defined(KATAMARI_BUILTIN_CONFIG)
  constexpr int kMsaaDefault = 2;
#else
  constexpr int kMsaaDefault = 0;
#endif
  add(T_MSAA, "msaa_level", false, {C(Tr(C_OFF), "1", "1"), C("2x", "2", "2"), C("4x", "4", "4"), C("8x", "8", "8")}, kMsaaDefault,
      std::string(Tr(H_MSAA)) + kMsaa8Help[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0] + (rex::cvar::GetFlagInfo("renut_taa_frames") ? kTaaText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0].msaa : ""));
  // Port 540 (pgr3-nx): MSAA and SMAA per console mode, when the per-mode keys rule (else the rows above stay as they
  // are: they write the keys that are read).
  {
    const ModeText& mode = kModeText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];
    SplitRow(s, "msaa_level", banjo::renut_gpu::MsaaPerMode(), mode);
  }
  // blur-nx (2026-11-18, the user: "make 4 core mode an option ... on by default and a warning that it is highly
  // reccomended to be left on").
  add(T_FOURCORE, "four_core_mode", true, on_off(), 0, Tr(H_FOURCORE));
  add(T_XBOXLAYOUT, "input_xbox_layout", false, on_off(), 0, Tr(H_XBOXLAYOUT));
  add(T_SIDEWAYS, "input_joycon_sideways", false, on_off(), 0, Tr(H_SIDEWAYS));
  add(T_SIDEWAYS_STICK, "input_joycon_sideways_stick", false, on_off(), 0, Tr(H_SIDEWAYS_STICK));
  // Port 540 (pgr3-nx): the right stick as the accelerator (input_right_stick_throttle; off by default; live). Only where
  // the key is defined (the Switch's input driver).
  if (rex::cvar::GetFlagInfo("input_right_stick_throttle")) {
    const ThrottleText& tt = kThrottleText[g_lang >= 0 && g_lang < kMenuLanguages ? g_lang : 0];
    PutRow(s, tt.label, "input_right_stick_throttle", {C(Tr(C_OFF), "false", "false"), C(Tr(C_ON), "true", "true")}, 0, tt.help);
  }
  // blur-nx (2026-11-18, the user: "add an option to the config please exposed to the user to change the button config
  // combo to open the menu"): input_menu_combo; any other set in the file shows as it is written.
  add(T_MENUBUTTONS, "input_menu_combo", false,
      {Q("A+B+X+Y+L+R", "A+B+X+Y+L+R"), Q("L+R+(-)", "L+R+MINUS"), Q("L+R+(+)", "L+R+PLUS"),
       Q("ZL+ZR+(-)", "ZL+ZR+MINUS"), Q(Tr(C_STICKS), "LSTICK+RSTICK")},
      0, TrS(H_MENUBUTTONS, file.c_str()));
  // blur-nx (2026-11-18, the user's requests): the menu's colour and font, both at once.
  add(T_MENUCOLOR, "menu_color", false,
      {Q(Tr(C_GREEN), "Green"), Q(Tr(C_YELLOW), "Yellow"), Q(Tr(C_RED), "Red"), Q(Tr(C_BLUE), "Blue"),
       Q(Tr(C_PURPLE), "Purple"), Q(Tr(C_PINK), "Pink"), Q(Tr(C_ORANGE), "Orange"), Q(Tr(C_WHITE), "White"),
       Q(Tr(C_RAINBOW), "Rainbow")},
      0, Tr(H_MENUCOLOR));
  // The render targets are made anew for these: at once since port 1980 (of presses close together the last), or once, when the menu closes.
  const bool at_once = REXCVAR_GET(menu_apply_at_once);
  for (Setting& x : s)
    for (const char* key : {"banjo_renut_render_height_handheld", "banjo_renut_render_height_docked",
                            "banjo_renut_dynamic_resolution_handheld", "banjo_renut_dynamic_resolution_docked",
                            "msaa_level", "msaa_level_handheld", "msaa_level_docked"})
      if (x.key == key)
        (at_once ? x.heavy : x.apply_on_close) = true;
  add(T_MENUFONT, "menu_font", false,
      {Q(Tr(C_SYSTEM), "System"), Q(Tr(C_PIXEL), "Pixel"), Q("Roboto", "Roboto"), Q("Karla", "Karla"),
       Q("Cousine", "Cousine")},
      0, Tr(H_MENUFONT));
  // Port 180 (the user, 2026-11-18): menu_background_opacity, under the colour and the font; Right: more solid.
  {
    std::vector<Choice> opacity;
    for (int p = 0; p <= 100; p += 10)
      opacity.push_back(Made(std::to_string(p) + " %", std::to_string(p), false));
    add(T_MENUOPACITY, "menu_background_opacity", false, std::move(opacity), 8, Tr(H_MENUOPACITY));  // 80 %
  }
  if (g_game_rows)  // banjo-nx (2026-11-19): the game's own rows (game_menu.h)
    g_game_rows(s, g_lang, file);
  if (const std::string hidden = REXCVAR_GET(menu_hidden_rows); !hidden.empty())  // port 1318
    std::erase_if(s, [&](const Setting& x) { return blur::KeyListed(hidden, x.key); });
  // Port 1866: what adjusts TAA goes with the rows that choose it (a game's hook or menu_hidden_rows can have taken them).
  const auto of = [](const char* first) { return [first](const Setting& x) { return x.key.starts_with(first); }; };
  if (std::none_of(s.begin(), s.end(), of("renut_aa_")))
    std::erase_if(s, of("renut_taa_"));
  return s;
}

struct XboxButton {
  const char* label;      // as it is (A, LB, ...), or
  int label_id;           // the table's (-1: none)
  const char* suffix;     // input_pN_<suffix>
  const char* by_letter;  // the default Switch button (as the file names it), by letter / by position
  const char* by_position;
};
const XboxButton kXboxButtons[] = {
    {"A", -1, "a", "A", "B"},
    {"B", -1, "b", "B", "A"},
    {"X", -1, "x", "X", "Y"},
    {"Y", -1, "y", "Y", "X"},
    {"LB", -1, "lb", "L", "L"},
    {"RB", -1, "rb", "R", "R"},
    {"LT", -1, "lt", "ZL", "ZL"},
    {"RT", -1, "rt", "ZR", "ZR"},
    {nullptr, X_START, "start", "PLUS", "PLUS"},
    {nullptr, X_BACK, "back", "MINUS", "MINUS"},
    {nullptr, X_LS, "ls", "LSTICK", "LSTICK"},
    {nullptr, X_RS, "rs", "RSTICK", "RSTICK"},
    {nullptr, C_DPAD_UP, "up", "UP", "UP"},
    {nullptr, C_DPAD_DOWN, "down", "DOWN", "DOWN"},
    {nullptr, C_DPAD_LEFT, "left", "LEFT", "LEFT"},
    {nullptr, C_DPAD_RIGHT, "right", "RIGHT", "RIGHT"},
};
constexpr const char* kResetKey = "#reset";

// Port 1247: 6 -> "0.06" (the file's number, whatever the C locale), and which keys are the Sticks tab's.
std::string Hundredths(int v) {
  return std::to_string(v / 100) + "." + std::to_string(v / 10 % 10) + std::to_string(v % 10);
}
bool IsStickKey(const std::string& key) {
  for (const char* stick : {"input_left_stick_", "input_right_stick_"})
    for (const char* name : {"deadzone", "anti_deadzone", "outer_deadzone", "curve"})
      if (key == std::string(stick) + name)
        return true;
  return false;
}

const char* XboxButtonName(const XboxButton& b) { return b.label ? b.label : Tr(b.label_id); }

void PutReset(std::vector<Setting>& s, const char* label, const std::string& help) {
  PutRow(s, label, kResetKey, {C(Tr(R_PRESS), "", "")}, 0, help, false, true);
}

[[gnu::cold]] std::vector<Setting> MakeControls(int player) {
  std::vector<Choice> buttons = {Made(Q(Tr(C_DEFAULT), ""))};
  for (const char* raw : {"A", "B", "X", "Y", "L", "R", "ZL", "ZR", "PLUS", "MINUS", "LSTICK", "RSTICK", "UP", "DOWN",
                          "LEFT", "RIGHT", "SL", "SR", "NONE"})
    buttons.push_back(Made(ButtonName(raw), raw, true));
  std::vector<Setting> s;
  for (const XboxButton& b : kXboxButtons) {
    PutRow(s, std::string("Xbox ") + XboxButtonName(b), "input_p" + std::to_string(player + 1) + "_" + b.suffix,
           std::vector<Choice>(buttons), 0, TrSD(H_CONTROL, XboxButtonName(b), player + 1));
  }
  PutReset(s, Tr(R_RESET), TrD(H_RESET, player + 1));
  return s;
}

int FindChoice(const Setting& s, const std::string& raw) {
  for (size_t i = 0; i < s.choices.size(); ++i)
    if (rex::string::compare_case(s.choices[i].raw.c_str(), raw.c_str()) == 0)
      return int(i);
  return -1;
}

[[gnu::cold]] std::string CurrentRaw(const Setting& s, std::string (*const get)(std::string_view) = rex::cvar::GetFlagByName) {
  // Port 1247: a stick's number as its row writes it (two decimals): the key's own text may be 0.060000. Another value: as it is.
  if (IsStickKey(s.key)) {
    const std::string raw = get(s.key);
    const double v = std::strtod(raw.c_str(), nullptr) * 100.0;
    if (std::isfinite(v) && v >= 0.0 && v <= 1000.0 && std::fabs(v - std::round(v)) < 1e-4)
      return Hundredths(int(std::lround(v)));
    return raw;
  }
  if (s.key == "frame_cap" && get == rex::cvar::GetFlagByName) {
    const int fps = BlurFrameCapNow();
    return fps <= 0 ? "Off" : std::to_string(fps);
  }
  // The LSFG rows (2026-12-17): the value in force. A size key at 0 (never picked) follows renut_lsfg_max_height;
  // the flow scale's 3 runs as 4.
  if (s.key == "renut_lsfg_height_handheld" || s.key == "renut_lsfg_height_docked") {
    const int lines = std::atoi(get(s.key).c_str());
    if (lines < 360 || lines > 1080)
      return get("renut_lsfg_max_height");
  }
  if (s.key == "renut_lsfg_flow" && get(s.key) == "3")
    return "4";
  // The user (2026-12-18): MAKO's sharpness as its row writes it (a tenth, one decimal): the key's own text may be 0.800000.
  if (s.key == "renut_mako_sharpness") {
    const std::string raw = get(s.key);
    const double v = std::strtod(raw.c_str(), nullptr);
    const long tenths = std::lround(v * 10.0);
    if (tenths >= 0 && tenths <= 10 && std::fabs(v * 10.0 - double(tenths)) < 1e-6)
      return tenths == 10 ? "1.0" : "0." + std::to_string(tenths);
    return raw;  // another value: shown as it is (the row's custom text)
  }
  return get(s.key);
}

// Port 1951 (svr2007-nx 1.1.0, seaman-271, 2026-12-27: settings back at their defaults after a restart): the next start has this choice
// with no line in the player's file. Not so where the port's built-in settings, or the key itself, have another value than the row's default.
[[gnu::cold]] bool HeldWithoutLine(const Setting& s) { return s.value == FindChoice(s, CurrentRaw(s, rex::cvar::ValueWithoutConfigFile)); }

const ImGuiKey kGamepadKeys[] = {
    ImGuiKey_GamepadFaceDown, ImGuiKey_GamepadFaceRight, ImGuiKey_GamepadFaceUp,   ImGuiKey_GamepadFaceLeft,
    ImGuiKey_GamepadDpadUp,   ImGuiKey_GamepadDpadDown,  ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadDpadRight,
    ImGuiKey_GamepadL1,       ImGuiKey_GamepadR1,        ImGuiKey_GamepadL2,       ImGuiKey_GamepadR2,
    ImGuiKey_GamepadStart,    ImGuiKey_GamepadBack,      ImGuiKey_GamepadL3,       ImGuiKey_GamepadR3,
    ImGuiKey_Escape,          ImGuiKey_F8,               ImGuiKey_Enter,           ImGuiKey_Backspace,
    ImGuiKey_UpArrow,         ImGuiKey_DownArrow,        ImGuiKey_LeftArrow,       ImGuiKey_RightArrow,
    ImGuiKey_PageUp,          ImGuiKey_PageDown,         ImGuiKey_X,
};

class ContextScope {
 public:
  explicit ContextScope(ImGuiContext* context) : previous_(ImGui::GetCurrentContext()) {
    ImGui::SetCurrentContext(context);
  }
  ~ContextScope() { ImGui::SetCurrentContext(previous_); }

 private:
  ImGuiContext* previous_;
};

bool Pressed(ImGuiKey a, ImGuiKey b = ImGuiKey_None, ImGuiKey c = ImGuiKey_None, bool repeat = true) {
  return ImGui::IsKeyPressed(a, repeat) || (b != ImGuiKey_None && ImGui::IsKeyPressed(b, repeat)) ||
         (c != ImGuiKey_None && ImGui::IsKeyPressed(c, repeat));
}

// Confirm by the layout, as ImGui's own (ApplyEntry): the bottom button with the Xbox layout, else A.
ImGuiKey ConfirmKey(const ImGuiIO& io) {
  return io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceRight : ImGuiKey_GamepadFaceDown;
}

ImGuiKey BackKey(const ImGuiIO& io) {
  return io.ConfigNavSwapGamepadButtons ? ImGuiKey_GamepadFaceDown : ImGuiKey_GamepadFaceRight;
}

bool ButtonPressed(const std::string& name, const ImGuiIO& io) {
  if (name == "A") return Pressed(ConfirmKey(io), ImGuiKey_Enter, ImGuiKey_None, false);
  if (name == "B") return Pressed(BackKey(io), ImGuiKey_Backspace, ImGuiKey_None, false);
  if (name == "X") return Pressed(ImGuiKey_GamepadFaceUp, ImGuiKey_X, ImGuiKey_None, false);
  if (name == "Left") return Pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow, false);
  if (name == "Right") return Pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow, false);
  const bool held = name[0] == 'L' ? ImGui::IsKeyDown(ImGuiKey_GamepadL1) || ImGui::IsKeyDown(ImGuiKey_PageUp)
                                   : ImGui::IsKeyDown(ImGuiKey_GamepadR1) || ImGui::IsKeyDown(ImGuiKey_PageDown);
  if (!held) return false;
  const std::string direction = name.substr(2);
  if (direction == "Up") return Pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_UpArrow, ImGuiKey_None, false);
  if (direction == "Down") return Pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_DownArrow, ImGuiKey_None, false);
  if (direction == "Left") return Pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_LeftArrow, ImGuiKey_None, false);
  return Pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_RightArrow, ImGuiKey_None, false);
}

// The tabs' names in the menu's language (DrawTabs).
std::string TabName(int i) {
  if (i == 0 && g_game_tab) return g_game_main_tab.name;
  if (i == 0) return Tr(T_TAB_SETTINGS);
  if (i == 1) return Tr(T_TAB_ACHIEVEMENTS);
  if (g_game_tab) return g_game_extra_tab.name;
  return TrD(T_TAB_CONTROLS, i - 1);
}

}  // namespace

int GameMenuLanguageRow() { return RowOfXLanguage(rex::system::EffectiveLanguage()); }
const char* GameMenuText(int id) { return Tr(id); }  // banjo-nx (2026-11-19): game_menu.h
std::vector<GameMenuDialog::Setting> GameMenuSettingsRows(int language_row, const std::string& file) {
  const int saved = g_lang;
  g_lang = language_row >= 0 && language_row < kMenuLanguages ? language_row : 0;
  std::vector<GameMenuDialog::Setting> rows = MakeSettings(file);
  g_lang = saved;
  return rows;
}
std::string GameMenuCurrentRaw(const GameMenuDialog::Setting& s) { return CurrentRaw(s); }

// ---- Fonts ----------------------------------------------------------------------------------------------------------

#if BANJO_RENUT_RENDERER
[[gnu::cold]] static std::vector<uint8_t> UnpackFont(const unsigned char* frame, size_t frame_size, size_t size, const char* name) {
  const char* why = "";
  std::vector<uint8_t> font = renut::UnpackBytes(frame, frame_size, size, nullptr, &why);  // port 1920
  if (font.empty())
    REXLOG_ERROR("[menu] the font {} does not unpack: {}", name, why);
  return font;
}
#endif

[[gnu::cold]] void AddGameMenuFonts(ImFontAtlas* atlas) {
  if (!atlas)
    return;
  // blur-nx (2026-11-18, the user: "add a couple font options as well for the UI including the debug pixelly font but
  // keep the current as default"): menu_font, baked at start (the Switch's drawer has a fixed atlas). The others are
  // Dear ImGui's own (misc/fonts: game_menu_fonts_packed.h), kept in the NRO.
  // The glyphs: Latin (with Latin Extended-A), Cyrillic, punctuation and the CJK forms the texts use; every character
  // of the menu's texts in its language at start (the language key, "System" the console's) and the languages' own
  // names; Japanese and Chinese: their common characters too (the game's achievements in them).
  static ImVector<ImWchar> s_ranges;
  {
    static const ImWchar kBase[] = {0x0020, 0x017F, 0x0400, 0x045F, 0x2010, 0x2027, 0x2190, 0x2193, 0x25B2, 0x25C0,
                                    0x3000, 0x303F, 0xFF01, 0xFF5E, 0};
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(kBase);
    const int lang = RowOfXLanguage(rex::system::EffectiveLanguage());
    for (int i = 0; i < kMenuTextCount; ++i)
      if (kMenuTextTable[lang][i])
        builder.AddText(kMenuTextTable[lang][i]);
    for (const char* n : kMenuLanguageNames)
      builder.AddText(n);
    if (g_game_glyphs)
      builder.AddText(g_game_glyphs(lang).c_str());
    if (lang == 8)
      builder.AddRanges(atlas->GetGlyphRangesJapanese());
    if (lang == 10 || lang == 11)
      builder.AddRanges(atlas->GetGlyphRangesChineseSimplifiedCommon());
    s_ranges.clear();
    builder.BuildRanges(&s_ranges);
    g_cjk_sizes_once = lang >= 8;
  }
  const ImWchar* kRanges = s_ranges.Data;
  const std::string& name = REXCVAR_GET(menu_font);
  auto is = [&](const char* n) { return rex::string::compare_case(name.c_str(), n) == 0; };
  ImFontConfig config;
  config.FontDataOwnedByAtlas = false;  // static data, or the system's shared memory
  config.OversampleH = 2;
  config.OversampleV = 1;
  const void* data = nullptr;
  int size = 0;
  const void* rest = nullptr;  // port 1975: another font for the letters this one lacks, in front of the console's
  int rest_size = 0;
// Port 1920: a font of the program's own, unpacked when it is first chosen (the default is the console's) and kept, as ImGui reads it for
// as long as the atlas lives.
#if BANJO_RENUT_RENDERER
#define RENUT_MENU_FONT(font)                                                                                  \
  do {                                                                                                         \
    static const auto& kept = *new std::vector<uint8_t>(UnpackFont(font, sizeof(font), font##_size, #font));   \
    if (!kept.empty())                                                                                         \
      data = kept.data(), size = int(kept.size());                                                             \
  } while (0)
#else
#define RENUT_MENU_FONT(font) (data = font, size = int(sizeof(font)))
#endif
  float sizes[4] = {22.0f, 33.0f, 18.0f, 27.0f};  // the rows' and the smaller text's, for 720 and 1080 lines
  if (is("Pixel") || is("Karla") || is("Cousine")) {
    // Port 1975: these are cut down: Karla has no c with a cedilla and no oe, all three no Polish and no Russian letters
    // (tools/tests/menu_font_letters_test.py). They come from Roboto; the console's font drew them as large as capitals, a PC as question marks.
    RENUT_MENU_FONT(kMenuFontRoboto);
    rest = data, rest_size = size;
  }
  if (is("Pixel")) {
    // ProggyTiny (10 px) at 2x and 3x, whole pixels (the debug overlay's font).
    RENUT_MENU_FONT(kMenuFontProggyTiny);
    config.OversampleH = 1;
    config.PixelSnapH = true;
    sizes[0] = 20.0f, sizes[1] = 30.0f, sizes[2] = 20.0f, sizes[3] = 30.0f;
  } else if (is("Roboto")) {
    RENUT_MENU_FONT(kMenuFontRoboto);
  } else if (is("Karla")) {
    RENUT_MENU_FONT(kMenuFontKarla);
  } else if (is("Cousine")) {
    RENUT_MENU_FONT(kMenuFontCousine);
    sizes[0] = 20.0f, sizes[1] = 30.0f, sizes[2] = 17.0f, sizes[3] = 25.0f;
  }
#if REX_PLATFORM_SWITCH
  const bool shared_fonts = REXCVAR_GET(menu_shared_fonts);  // port 700
  if (shared_fonts)
    plInitialize(0 /* PlServiceType_User */);  // for the shared fonts (System, and the merged ones)
  if (!data && shared_fonts) {  // System (the default): the console's shared font
    BlurPlFontData font{};
    if (plGetSharedFontByType(&font, 0 /* PlSharedFontType_Standard */) == 0 && font.address && font.size) {
      data = font.address;
      size = int(font.size);
    }
  }
#endif
  if (!data) {  // no system font (the PC): Roboto
    RENUT_MENU_FONT(kMenuFontRoboto);
    if (!data)
      return;  // (no memory to unpack it: ImGui's current font draws the menu)
  }
#undef RENUT_MENU_FONT
  void* bytes = const_cast<void*>(data);
  g_size_main[0] = sizes[0], g_size_main[1] = sizes[1], g_size_text[0] = sizes[2], g_size_text[1] = sizes[3];
  // The console's fonts merged in for the glyphs the chosen one lacks (Cyrillic, CJK, the languages' own names): the
  // standard (Latin, Cyrillic, Japanese), Korean, and the two Chinese ones.
  auto add = [&](float px) {
    ImFont* f = atlas->AddFontFromMemoryTTF(bytes, size, px, &config, kRanges);
    if (rest && rest != data) {
      ImFontConfig merge = config;
      merge.MergeMode = true;
      merge.PixelSnapH = false;  // (Pixel's own)
      merge.OversampleH = 2;
      atlas->AddFontFromMemoryTTF(const_cast<void*>(rest), rest_size, px, &merge, kRanges);
    }
#if REX_PLATFORM_SWITCH
    for (int type : {0 /* Standard */, 4 /* KO */, 1 /* ChineseSimplified */, 3 /* ChineseTraditional */}) {
      if (!REXCVAR_GET(menu_shared_fonts))  // port 700
        break;
      BlurPlFontData shared{};
      if (plGetSharedFontByType(&shared, type) != 0 || !shared.address || !shared.size || shared.address == data)
        continue;
      ImFontConfig merge = config;
      merge.MergeMode = true;
      merge.FontDataOwnedByAtlas = false;
      merge.PixelSnapH = false;
      merge.OversampleH = 2;
      atlas->AddFontFromMemoryTTF(shared.address, int(shared.size), px, &merge, kRanges);
    }
#endif
    return f;
  };
  // Japanese and Chinese (thousands of characters) at the 720-line sizes only; a 1080-line display scales them.
  g_font_small = add(sizes[0]);
  g_font_small_text = add(sizes[2]);
  g_font_large = g_cjk_sizes_once ? g_font_small : add(sizes[1]);
  g_font_large_text = g_cjk_sizes_once ? g_font_small_text : add(sizes[3]);
}

// ---- The dialog -----------------------------------------------------------------------------------------------------

GameMenuDialog::GameMenuDialog(rex::ui::ImGuiDrawer* drawer, std::filesystem::path config_path,
                               std::function<rex::Runtime*()> runtime,
                               std::function<rex::ui::ImmediateDrawer*()> immediate_drawer)
    : rex::ui::ImGuiDialog(drawer),
      config_path_(std::move(config_path)),
      runtime_(std::move(runtime)),
      immediate_drawer_(std::move(immediate_drawer)) {
  rex::ui::RegisterBind("bind_game_menu", "F8", "Open or close the game menu (A+B+X+Y+L+R on the Switch)",
                        [this] { Toggle(); });
  g_dialog = this;
}

GameMenuDialog::~GameMenuDialog() {
  g_dialog = nullptr;
  rex::ui::UnregisterBind("bind_game_menu");
  if (state_ != State::kClosed)
    rex::ui::SetGameInputBlocked(false);
}

void GameMenuDialog::Toggle() {
  if (state_ == State::kClosed)
    Open();
  else if (state_ == State::kOpening || state_ == State::kOpen)
    BeginClose();
}

void GameMenuDialog::OpenExtraTab() {
  if (state_ == State::kOpening || state_ == State::kOpen)
    return;
  Open();
  RefreshLiveTabs();
  if (ExtraTab())
    tab_ = kExtra;
}

// pgr4-nx (2026-12-11, blacklight_reswitch's): the menus open, for frame generation's pause
// (renut_engine/gpu/backend/lsfg_present.cpp); the overlay always has a frame of its own, so its draws cannot tell.
std::atomic<uint32_t> g_lsfg_pause{0};

void SetLsfgPause(LsfgPause who, bool on) {
  if (on)
    g_lsfg_pause.fetch_or(who, std::memory_order_relaxed);
  else
    g_lsfg_pause.fetch_and(~uint32_t(who), std::memory_order_relaxed);
}

void GameMenuDialog::Open() {
  // The menu's language: the game's (the language key's choice, "System" the console's), as the game shows it: its own
  // data's language for that one (English when the game lacks it). The rows take it at their first open, and again
  // when it differs (the game's data may load after a first open).
  const int lang = UiLanguage();
  if (!loaded_ || lang != g_lang) {
    g_lang = lang;
    if (loaded_)
      Relabel();
  }
  g_game_main_tab.opened = g_game_extra_tab.opened = true;
  help_height_ = 0.0f;
  LoadValues();
  rex::ui::SetGameInputBlocked(true);
  state_ = State::kOpening;
  SetLsfgPause(kLsfgPausePortMenu, true);
  if (rex::input::InputSystem* const input = Input())  // port 1570
    input->SetMenuOpen(true);
  scroll_to_row_ = true;
  draws_since_open_ = 0;  // port 436
  REXLOG_INFO("game menu: open");
}

void GameMenuDialog::BeginClose() {
  // What waits for this takes its last choice now, once; so does a heavy row's that has not been taken yet (port 1980).
  for (Setting& s : settings_)
    if ((s.apply_on_close || (s.heavy && heavy_.waiting())) && s.dirty)
      Apply(s);
  heavy_.Forget();
  Save();
  g_game_main_tab.waiting_row.clear();
  g_game_extra_tab.waiting_row.clear();
  state_ = State::kClosing;
  SetLsfgPause(kLsfgPausePortMenu, false);
  if (rex::input::InputSystem* const input = Input())  // port 1570: a test buzz ends
    input->SetMenuOpen(false);
  REXLOG_INFO("game menu: closed");
}

int GameMenuDialog::UiLanguage() const {
  uint32_t lang = rex::system::EffectiveLanguage();
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  if (runtime && runtime->kernel_state()) {
    const auto db = runtime->kernel_state()->title_xdbf();
    if (db.is_valid())
      lang = uint32_t(db.GetExistingLanguage(static_cast<rex::system::XLanguage>(lang)));
  }
  return RowOfXLanguage(lang);
}

[[gnu::cold]] void GameMenuDialog::Relabel() {
  auto copy = [](std::vector<Setting>& to, const std::vector<Setting>& from) {
    for (size_t i = 0; i < to.size() && i < from.size(); ++i) {
      to[i].label = from[i].label;
      to[i].help = from[i].help;
      for (size_t j = 0; j < to[i].choices.size() && j < from[i].choices.size(); ++j)
        to[i].choices[j].label = from[i].choices[j].label;
    }
  };
  if (!g_game_tab)
    copy(settings_, MakeSettings(config_path_.filename().string()));
  for (int p = 0; p < 4; ++p)
    copy(controls_[p], MakeControls(p));
}

[[gnu::cold]] void GameMenuDialog::LoadValues() {
  if (!loaded_) {
    if (!g_game_tab)
      settings_ = MakeSettings(config_path_.filename().string());
    for (int p = 0; p < 4; ++p)
      controls_[p] = MakeControls(p);
  }
  auto load = [&](Setting& s) {
    if (s.key == kResetKey)
      return;
    if (s.action) {
      if (!loaded_)
        s.value = s.default_choice;
      return;
    }
    // A * setting keeps what was chosen for the next start; the others show what the game runs with now.
    if (loaded_ && (s.restart || s.dirty))
      return;
    const std::string raw = CurrentRaw(s);
    s.value = FindChoice(s, raw);
    if (s.value < 0)
      s.custom = s.key == kRumbleStrengthKey ? raw + " %" : raw;
    if (!loaded_)
      s.running = s.value;
  };
  for (Setting& s : settings_)
    load(s);
  for (auto& player : controls_)
    for (Setting& s : player)
      load(s);
  loaded_ = true;
}

bool GameMenuDialog::ExtraTab() const { return g_game_tab && !extra_.empty(); }

bool GameMenuDialog::LiveTab(int tab) const {
  return g_game_tab && (tab == kSettings ? !settings_.empty() : tab == kExtra && ExtraTab());
}

std::vector<GameMenuDialog::Setting>& GameMenuDialog::RowsOf(int tab) {
  if (tab == kSettings)
    return settings_;
  return g_game_tab ? extra_ : controls_[tab - kP1];
}

void GameMenuDialog::RefreshLiveTabs() {
  if (!g_game_tab)
    return;
  RefreshLiveTab(kSettings);
  RefreshLiveTab(kExtra);
}

void GameMenuDialog::RefreshLiveTab(int tab) {
  const GameMenuLiveTabHook hook = tab == kSettings ? g_game_tab : g_game_extra;
  GameMenuTab& state = LiveTabState(tab);
  std::vector<Setting>& shown = RowsOf(tab);
  std::vector<Setting> rows;
  int& row = row_[tab];
  const int before = state.row = row;
  if (!hook || !hook(rows, g_lang, state))
    rows.clear();
  state.opened = false;
  for (Setting& next : rows)
    for (const Setting& old : shown)
      if (!next.instant && old.key == next.key && old.choices.size() == next.choices.size())
        next.value = old.value;
  if (state.row != before) {
    row = state.row;
  } else if (row < int(shown.size())) {
    const std::string& key = shown[size_t(row)].key;
    const auto same = std::find_if(rows.begin(), rows.end(), [&](const Setting& next) { return next.key == key; });
    if (same != rows.end()) row = int(same - rows.begin());
  }
  shown = std::move(rows);
  row = std::clamp(row, 0, std::max(0, int(shown.size()) - 1));
  if (row != before && tab == tab_)
    scroll_to_row_ = true;
}

void GameMenuDialog::Change(Setting& s, int step) {
  if (s.key == kResetKey) {
    for (auto& player : controls_)
      if (&player.back() == &s)
        for (Setting& b : player)
          if (b.key != kResetKey && b.value != b.default_choice) {
            b.value = b.default_choice;
            b.dirty = true;
            Apply(b);
          }
    return;
  }
  const int n = int(s.choices.size());
  if (n == 0)
    return;
  if (s.no_wrap) {  // port 1247: from a value of the file's own, its default (port 1570: the rumble's strength, the choice next to it)
    const int own = s.key == kRumbleStrengthKey ? RumbleChoiceFrom(std::atoi(s.custom.c_str()), step) : s.default_choice;
    const int to = s.value < 0 ? own : std::clamp(s.value + step, 0, n - 1);
    if (to == s.value)
      return;
    s.value = to;
  } else {
    s.value = s.value < 0 ? (step > 0 ? 0 : n - 1) : (s.value + step % n + n) % n;
  }
  if (s.action && !s.instant)
    return;
  s.dirty = true;
  if (!s.apply_on_close && (!s.heavy || heavy_.Press(ImGui::GetTime())))
    Apply(s);
}

void GameMenuDialog::Apply(Setting& s) {
  if (s.action) {
    if (g_game_command && s.value >= 0 && !s.choices[size_t(s.value)].raw.empty())
      g_game_command(s.choices[size_t(s.value)].raw);
    if (s.value >= 0 && s.choices[size_t(s.value)].closes)
      BeginClose();
    return;
  }
  if (s.restart || s.value < 0)
    return;  // read at start: written for the next one
  const Choice& c = s.choices[size_t(s.value)];
  if (s.key == "frame_cap") {
    BlurSetFrameCapLive(c.raw == "Off" ? 0 : c.raw == "Game" ? -2 : std::atoi(c.raw.c_str()));  // pgr3-nx: -2 "Game"
    return;
  }
  if (s.key == "menu_font") {  // the atlas made again before the next frame, with this font
    rex::cvar::SetFlagByName(s.key, c.raw);
    imgui_drawer()->RequestFontRebuild();
    return;
  }
  if (s.key == "input_menu_combo") {  // the driver's own copy (the key's string is read at start only), and the key
    rex::cvar::SetFlagByName(s.key, c.raw);  // (the row reads it back at the next opening: the first test showed the old)
#if REX_PLATFORM_SWITCH
    rex::input::nx::SetGameMenuCombo(c.raw);
#endif
    return;
  }
  if (!rex::cvar::SetFlagByName(s.key, c.raw))
    REXLOG_WARN("game menu: {} = {} not taken", s.key, c.raw);
  if (rex::input::InputSystem* const input = s.key == kRumbleStrengthKey ? Input() : nullptr)
    input->TestRumble();  // port 1570: the controller in use buzzes for a moment (not with Rumble off, or at 0 %)
  if (s.key == "renut_lsfg_mode" || s.key == "renut_lsfg_performance") {  // port 1120
    renut::gpu::lsfg_status::SetGeneratorError({});  // of the last choice; the next generator says its own
    LsfgPrepare(true);
  }
#if REX_PLATFORM_SWITCH
  if (s.key.rfind("input_p", 0) == 0)
    rex::input::nx::RebuildButtonMaps();
#endif
}

[[gnu::cold]] void GameMenuDialog::Save() {
  std::vector<FileEdit> edits;
  auto collect = [&](Setting& s) {
    if (s.action) {
      s.dirty = false;
      return;
    }
    if (!s.dirty || s.key == kResetKey || s.value < 0)
      return;
    s.dirty = false;
    FileEdit e;
    e.key = s.key;
    if (!s.always_in_file && s.value == s.default_choice && HeldWithoutLine(s))
      e.remove = true;
    else
      e.toml = s.choices[size_t(s.value)].toml;
    edits.push_back(std::move(e));
  };
  for (Setting& s : settings_)
    collect(s);
  for (auto& player : controls_)
    for (Setting& s : player)
      collect(s);
  if (edits.empty())
    return;
  const bool ok = UpdateConfigFile(config_path_, edits);
  REXLOG_INFO("game menu: {} setting(s) written to {}{}", edits.size(), config_path_.string(), ok ? "" : ": FAILED");
#if REX_PLATFORM_SWITCH
  // The four-core option's file at once (the forwarder's NPDM), so the next start has the cores it says.
  for (const FileEdit& e : edits)
    if (e.key == "four_core_mode")
      REXLOG_INFO("game menu: four-core mode {}: {}", e.toml, RexSwitchApplyFourCoreMode(e.toml == "true" ? 1 : 0));
#endif
}

rex::system::AchievementManager* GameMenuDialog::Achievements() const {
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  return runtime && runtime->kernel_state() ? &runtime->kernel_state()->achievements() : nullptr;
}

rex::input::InputSystem* GameMenuDialog::Input() const {
  rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
  return runtime ? static_cast<rex::input::InputSystem*>(runtime->input_system()) : nullptr;
}

bool GameMenuDialog::AnyButtonDown() const {
  for (ImGuiKey k : kGamepadKeys)
    if (ImGui::IsKeyDown(k))
      return true;
  return false;
}

void GameMenuDialog::Press(const Setting& s, const Button& button) {
  LiveTabState(tab_).waiting_row = button.waits ? s.key : std::string();
  if (s.only_buttons)
    state_ = State::kOpening;
  if (!button.raw.empty())
    g_game_command(button.raw);
  if (button.closes)
    BeginClose();
}

bool GameMenuDialog::PressButtons(const ImGuiIO& io) {
  if (!LiveTab(tab_))
    return false;
  const Setting& s = RowsOf(tab_)[size_t(row_[tab_])];
  if (!s.only_buttons)
    LiveTabState(tab_).waiting_row.clear();
  for (const Button& button : s.buttons)
    if (ButtonPressed(button.press, io)) {
      Press(s, button);
      return true;
    }
  return s.only_buttons;
}

void GameMenuDialog::Run(Setting& s) {
  const auto confirm = std::find_if(s.buttons.begin(), s.buttons.end(), [](const Button& b) { return b.press == "A"; });
  if (confirm != s.buttons.end())
    Press(s, *confirm);
  else if (s.action && !s.instant)
    Apply(s);
  else
    Change(s, +1);
}

int GameMenuDialog::TabCount() const { return !g_game_tab ? int(kTabCount) : ExtraTab() ? kExtra + 1 : int(kExtra); }

int GameMenuDialog::RowCount() const {
  if (tab_ == kSettings)
    return int(settings_.size());
  if (tab_ == kAchievements) {
    rex::system::AchievementManager* manager = Achievements();
    return manager ? int(manager->ListAchievements().size()) : 0;
  }
  return int((g_game_tab ? extra_ : controls_[tab_ - kP1]).size());
}

void GameMenuDialog::OnDraw(ImGuiIO& io) {
  if (state_ == State::kClosed)
    return;
  const ContextScope context(io.Ctx);
  rex::ui::NoteGameInputBlockDrawn();  // port 524 (lp3-nx): the input block holds while the menu is drawn
  // Port 436 (2026-11-30; Theft4-NX's U21): proof in the log that the menu is drawn and presented, not only open (its
  // first frame and its 120th), with the overlay's counts.
  if (++draws_since_open_ == 1 || draws_since_open_ == 120) {
#if BANJO_RENUT_RENDERER
    const std::string overlay = renut::gpu::OverlayDiag();
#else
    const std::string overlay = "not Renut's renderer";
#endif
    REXLOG_INFO("game menu: frame {} drawn ({:.0f}x{:.0f}); the overlay so far: {}", draws_since_open_, io.DisplaySize.x,
                io.DisplaySize.y, overlay);
  }
  if (state_ == State::kClosing) {
    // Nothing drawn; the game gets its controllers back once every button is up (the + that closed the menu too).
    if (!AnyButtonDown()) {
      rex::ui::SetGameInputBlocked(false);
      state_ = State::kClosed;
    }
    return;
  }
  if (heavy_.Due(ImGui::GetTime()))  // port 1980
    for (Setting& s : settings_)
      if (s.heavy && s.dirty)
        Apply(s);
  if (state_ == State::kOpening && !AnyButtonDown())
    state_ = State::kOpen;  // the six buttons that opened it are up: from now on the presses are the menu's

  ImFont* font = MenuFont(io);
  if (font)
    ImGui::PushFont(font, MenuFontSize(io));
  const float scale = font ? 1.0f : std::max(1.0f, io.DisplaySize.y / 720.0f) * 1.55f;

  // ---- Input (the menu's own: the window takes no ImGui navigation) ----
  const int before_tab = tab_;
  RefreshLiveTabs();
  tab_ = std::min(tab_, TabCount() - 1);
  if (state_ == State::kOpen) {
    if (Pressed(ImGuiKey_GamepadStart, ImGuiKey_Escape, ImGuiKey_None, false)) {
      if (font)
        ImGui::PopFont();
      BeginClose();
      return;
    }
  }
  if (state_ == State::kOpen && !PressButtons(io)) {
    if (Pressed(ImGuiKey_GamepadL1, ImGuiKey_PageUp, ImGuiKey_None, false))
      tab_ = (tab_ + TabCount() - 1) % TabCount();
    if (Pressed(ImGuiKey_GamepadR1, ImGuiKey_PageDown, ImGuiKey_None, false))
      tab_ = (tab_ + 1) % TabCount();
    const int rows = RowCount();
    int& row = row_[tab_];
    if (rows > 0) {
      if (Pressed(ImGuiKey_GamepadDpadUp, ImGuiKey_GamepadLStickUp, ImGuiKey_UpArrow)) {
        row = (row + rows - 1) % rows;
        scroll_to_row_ = true;
      }
      if (Pressed(ImGuiKey_GamepadDpadDown, ImGuiKey_GamepadLStickDown, ImGuiKey_DownArrow)) {
        row = (row + 1) % rows;
        scroll_to_row_ = true;
      }
      row = std::clamp(row, 0, rows - 1);
      if (tab_ != kAchievements) {
        Setting& s = RowsOf(tab_)[size_t(row)];
        const bool repeat = !LiveTab(tab_);
        if (Pressed(ImGuiKey_GamepadDpadLeft, ImGuiKey_GamepadLStickLeft, ImGuiKey_LeftArrow, repeat))
          Change(s, -1);
        if (Pressed(ImGuiKey_GamepadDpadRight, ImGuiKey_GamepadLStickRight, ImGuiKey_RightArrow, repeat))
          Change(s, +1);
        if (s.keys.empty() && Pressed(ConfirmKey(io), ImGuiKey_Enter, ImGuiKey_None, false))
          Run(s);
      }
    }
  }
  if (tab_ != before_tab)
    scroll_to_row_ = true;

  // ---- The window ----
  // Sized to its contents (the user: "get rid of some white space at the bottom"): the tabs, the list in whole rows, the
  // footer; centred. The same height on every tab.
  SetTheme(REXCVAR_GET(menu_color), ImGui::GetTime());
  const float font_px = font ? MenuFontSize(io) : ImGui::GetFontSize() * scale;
  row_height_ = std::floor(font_px * 1.75f);
  PickTextFont(io);
  const ImVec2 pad(22.0f, 12.0f);
  const float win_w = std::floor(io.DisplaySize.x * 0.88f);
  const float tabs_h = font_px * 2.4f + 6.0f;  // DrawTabs: the bar, the line under it, a gap
  const float footer = FooterHeight(win_w - 2.0f * pad.x);
  const float room = io.DisplaySize.y * 0.92f - 2.0f * pad.y - tabs_h - footer;
  const float list = std::max(row_height_, std::floor(room / row_height_) * row_height_);
  if (std::exchange(list_height_, list) != list)
    scroll_to_row_ = true;
  const float win_h = 2.0f * pad.y + tabs_h + list + footer + 2.0f;
  ImGui::SetNextWindowPos(ImVec2(std::floor((io.DisplaySize.x - win_w) * 0.5f), std::floor((io.DisplaySize.y - win_h) * 0.5f)),
                          ImGuiCond_Always);
  ImGui::SetNextWindowSize(ImVec2(win_w, win_h), ImGuiCond_Always);
  ImGui::SetNextWindowFocus();
  ImGui::PushStyleColor(ImGuiCol_WindowBg, BackgroundBlack());  // port 180: menu_background_opacity
  ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
  ImGui::PushStyleColor(ImGuiCol_Border, kAccent);
  ImGui::PushStyleColor(ImGuiCol_Text, kText);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, kPanel);
  ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, kAccentDim);
  ImGui::PushStyleColor(ImGuiCol_PlotHistogram, kAccent);
  ImGui::PushStyleColor(ImGuiCol_FrameBg, kAccentDark);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 10.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, pad);
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar |
                                 ImGuiWindowFlags_NoScrollWithMouse;
  if (ImGui::Begin("##blur_game_menu", nullptr, flags)) {
    if (!font)
      ImGui::SetWindowFontScale(scale);
    const float width = ImGui::GetContentRegionAvail().x;
    DrawTabs(width);
    // The Achievements tab has no help: its list takes the footer's help space (the window's height stays).
    const float footer_here = tab_ == kAchievements ? FooterKeysHeight() : footer;
    ImGui::BeginChild("##list", ImVec2(0.0f, list + footer - footer_here), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
    if (!font)
      ImGui::SetWindowFontScale(scale);
    if (tab_ == kSettings)
      DrawSettingsRows(settings_, false, 0);
    else if (tab_ == kAchievements)
      DrawAchievements();
    else
      DrawSettingsRows(RowsOf(tab_), !g_game_tab, tab_ - kP1);
    ImGui::EndChild();
    DrawFooter(footer_here);
  }
  ImGui::End();
  ImGui::PopStyleVar(4);
  ImGui::PopStyleColor(8);
  if (font)
    ImGui::PopFont();
}

void GameMenuDialog::DrawTabs(float width) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float font = ImGui::GetFontSize();
  const float height = font * 1.9f;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  // L and R at the ends, the tabs between them, as the mockup: names split by bars. The names in the rows' font when
  // they fit between L and R, else in the smaller text's (the console's first test: P3 and P4 ran off the right).
  const float hint_w = font * 1.6f;
  auto hint = [&](float x, const char* t) {
    const ImVec2 a(x, origin.y + height * 0.14f), b(x + hint_w, origin.y + height * 0.86f);
    dl->AddRect(a, b, U32(kAccentDim), 5.0f, 0, 2.0f);
    const ImVec2 ts = ImGui::CalcTextSize(t);
    dl->AddText(ImVec2(a.x + (hint_w - ts.x) * 0.5f, origin.y + (height - ts.y) * 0.5f), U32(kTextDim), t);
  };
  hint(origin.x, "L");
  hint(origin.x + width - hint_w, "R");
  const float room = width - 2.0f * (hint_w + font * 0.6f);
  ImFont* tab_font = ImGui::GetFont();
  float tab_size = font;
  float sep = font * 1.1f, pad = font * 0.45f;
  const std::string title = LiveTab(tab_) ? LiveTabState(tab_).title : std::string();
  const int first = title.empty() ? 0 : tab_, last = title.empty() ? TabCount() : tab_ + 1;
  auto total_of = [&](ImFont* f, float size, float s) {
    float total = 0.0f;
    for (int i = first; i < last; ++i)
      total += f->CalcTextSizeA(size, FLT_MAX, 0.0f, (title.empty() ? TabName(i) : title).c_str()).x + (i > first ? s : 0.0f);
    return total;
  };
  if (total_of(tab_font, tab_size, sep) > room) {
    tab_font = g_text_font;
    tab_size = g_text_size;
    sep = tab_size * 1.1f;
    pad = tab_size * 0.45f;
  }
  const float total = total_of(tab_font, tab_size, sep);
  float x = origin.x + hint_w + font * 0.6f + std::max(0.0f, (room - total) * 0.5f);
  for (int i = first; i < last; ++i) {
    if (i > first) {
      const ImVec2 bar(x + sep * 0.5f, origin.y + height * 0.22f);
      dl->AddLine(bar, ImVec2(bar.x, origin.y + height * 0.78f), U32(kAccentDim), 2.0f);
      x += sep;
    }
    const std::string name = title.empty() ? TabName(i) : title;
    const ImVec2 ts = tab_font->CalcTextSizeA(tab_size, FLT_MAX, 0.0f, name.c_str());
    const ImVec2 a(x - pad, origin.y + height * 0.1f), b(x + ts.x + pad, origin.y + height * 0.9f);
    ImGui::SetCursorScreenPos(a);
    ImGui::PushID(i);
    ImGui::InvisibleButton("##tab", ImVec2(b.x - a.x, b.y - a.y));
    if (ImGui::IsItemClicked() && state_ == State::kOpen && tab_ != i) {
      tab_ = i;
      scroll_to_row_ = true;
    }
    ImGui::PopID();
    if (i == tab_)
      dl->AddRectFilled(a, b, U32(kAccent), 6.0f);
    dl->AddText(tab_font, tab_size, ImVec2(x, origin.y + (height - ts.y) * 0.5f),
                i == tab_ ? U32(kBlack, 1.0f / kBlack.w) : U32(kText), name.c_str());
    x += ts.x;
  }
  // The thick line under the tabs (with Rainbow, the hues along it, turning).
  if (g_rainbow) {
    constexpr int kParts = 12;
    const float x0 = origin.x - 4.0f, w = width + 8.0f;
    for (int i = 0; i < kParts; ++i) {
      const ImU32 c0 = U32(Hue(g_rainbow_hue + float(i) / kParts)), c1 = U32(Hue(g_rainbow_hue + float(i + 1) / kParts));
      dl->AddRectFilledMultiColor(ImVec2(x0 + w * i / kParts, origin.y + height + 2.0f),
                                  ImVec2(x0 + w * (i + 1) / kParts, origin.y + height + 6.0f), c0, c1, c1, c0);
    }
  } else {
    dl->AddRectFilled(ImVec2(origin.x - 4.0f, origin.y + height + 2.0f),
                      ImVec2(origin.x + width + 4.0f, origin.y + height + 6.0f), U32(kAccent));
  }
  ImGui::SetCursorScreenPos(ImVec2(origin.x, origin.y + height + 6.0f + font * 0.5f));
  ImGui::Dummy(ImVec2(width, 0.0f));
}

void GameMenuDialog::DrawSettingsRows(std::vector<Setting>& rows, bool controls, int player) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  const float value_x = width * 0.52f;
  const float value_w = width - value_x - pad;
  const float arrow_w = font * 1.6f;
  const bool by_position = rex::cvar::GetFlagByName("input_xbox_layout") == "true";
  int& selected = row_[tab_];
  for (size_t i = 0; i < rows.size(); ++i) {
    Setting& s = rows[i];
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##row", ImVec2(width, row_height_));
    if (ImGui::IsItemClicked() && state_ == State::kOpen) {
      const float mx = ImGui::GetIO().MousePos.x - p.x;
      if (s.key != kResetKey && mx >= value_x && mx < value_x + arrow_w)
        Change(s, -1);
      else if (mx >= value_x + value_w - arrow_w || s.key == kResetKey)
        Change(s, +1);
      else if (sel && mx >= value_x)
        Run(s);
      selected = int(i);
    }
    if (sel && scroll_to_row_) {
      // Whole rows: the chosen one in the middle where the list allows.
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_height_ + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(rows.size()) - visible));
      ImGui::SetScrollY(float(first) * row_height_);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    // The row: a band and a bar for the chosen one, a thin line under the others.
    const ImVec2 a(p.x, p.y + 2.0f), b(p.x + width, p.y + row_height_ - 2.0f);
    if (sel) {
      dl->AddRectFilled(a, b, U32(kAccentDark), 6.0f);
      dl->AddRectFilled(a, ImVec2(a.x + 5.0f, b.y), U32(kAccent), 2.0f);
    } else {
      dl->AddLine(ImVec2(a.x + pad, b.y + 1.0f), ImVec2(b.x - pad, b.y + 1.0f), U32(kAccentDim, 0.35f), 1.0f);
    }
    const float ty = p.y + (row_height_ - font) * 0.5f;
    std::string label = s.label;
    dl->AddText(ImVec2(p.x + pad * 1.6f, ty), U32(sel ? kText : kTextDim), label.c_str());
    if (s.restart) {
      const float lw = ImGui::CalcTextSize(label.c_str()).x;
      dl->AddText(ImVec2(p.x + pad * 1.6f + lw + font * 0.15f, ty), U32(kAccent), "*");
    }
    // The value, between its arrows.
    std::string value;
    if (s.key == kResetKey) {
      value = s.choices[0].label;
    } else if (s.value < 0) {
      value = s.custom;
    } else if (controls && s.value == 0) {
      // "Default (B)": the Switch button the layout gives this Xbox button.
      const XboxButton& xb = kXboxButtons[i < std::size(kXboxButtons) ? i : 0];
      value = TrS(C_DEFAULT_OF, ButtonName(by_position ? xb.by_position : xb.by_letter).c_str());
    } else {
      value = s.choices[size_t(s.value)].label;
    }
    const bool pending = s.restart && s.value != s.running;
    const bool warn = s.warn || (s.key == "four_core_mode" && s.value != s.default_choice);  // Off: the warning's colour
    const ImVec2 vs = ImGui::CalcTextSize(value.c_str());
    const float vx = p.x + value_x + (value_w - vs.x) * 0.5f;
    const ImVec4 tint = s.dim && !sel ? kTextDim : warn ? kWarn : pending ? kPending : sel ? kAccent : kText;
    dl->AddText(ImVec2(vx, ty), U32(tint), value.c_str());
    if (s.opens) {
      const float cy = p.y + row_height_ * 0.5f, h = font * 0.28f, rx = p.x + value_x + value_w - arrow_w * 0.35f;
      const ImVec2 points[] = {ImVec2(rx - h, cy - h), ImVec2(rx, cy), ImVec2(rx - h, cy + h)};
      dl->AddPolyline(points, 3, U32(kAccent), 0, 2.5f);
    }
    if (sel && s.key != kResetKey && s.choices.size() > 1 && !s.only_buttons) {
      const float cy = p.y + row_height_ * 0.5f, h = font * 0.32f;
      const float lx = p.x + value_x + arrow_w * 0.35f, rx = p.x + value_x + value_w - arrow_w * 0.35f;
      dl->AddTriangleFilled(ImVec2(lx, cy), ImVec2(lx + h * 1.3f, cy - h), ImVec2(lx + h * 1.3f, cy + h), U32(kAccent));
      dl->AddTriangleFilled(ImVec2(rx, cy), ImVec2(rx - h * 1.3f, cy - h), ImVec2(rx - h * 1.3f, cy + h), U32(kAccent));
    }
    if (pending) {
      const char* tag = Tr(F_NEXT);
      const ImVec2 tsz = TextSize(tag);
      const float tx = std::min(vx + vs.x + font * 0.6f, p.x + width - tsz.x - pad);
      dl->AddText(g_text_font, g_text_size, ImVec2(tx, ty + (font - g_text_size) * 0.7f), U32(kPending, 0.85f), tag);
    }
  }
  const ImVec2 at = ImGui::GetWindowPos();
  const float x = at.x + width * 0.5f, h = font * 0.28f;
  if (ImGui::GetScrollY() > 1.0f)
    dl->AddTriangleFilled(ImVec2(x, at.y), ImVec2(x + h * 1.4f, at.y + h), ImVec2(x - h * 1.4f, at.y + h), U32(kAccent));
  if (ImGui::GetScrollY() < ImGui::GetScrollMaxY() - 1.0f) {
    const float bottom = at.y + ImGui::GetWindowHeight();
    dl->AddTriangleFilled(ImVec2(x, bottom), ImVec2(x - h * 1.4f, bottom - h), ImVec2(x + h * 1.4f, bottom - h),
                          U32(kAccent));
  }
  (void)player;
}

void GameMenuDialog::DrawAchievements() {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float pad = font * 0.7f;
  rex::system::AchievementManager* manager = Achievements();
  if (!manager) {
    ImGui::TextColored(kTextDim, "%s", Tr(A_NOT_LOADED));
    return;
  }
  if (!icons_) {
    rex::ui::ImmediateDrawer* immediate = immediate_drawer_ ? immediate_drawer_() : nullptr;
    rex::Runtime* runtime = runtime_ ? runtime_() : nullptr;
    if (immediate && runtime)
      icons_ = std::make_unique<rex::ui::AchievementIconCache>(immediate, runtime);
  }
  const auto list = manager->ListAchievements();
  int unlocked = 0, earned = 0, total = 0;
  for (const auto& a : list) {
    total += int(a.gamerscore);
    if (manager->IsUnlocked(a.id)) {
      ++unlocked;
      earned += int(a.gamerscore);
    }
  }
  if (list.empty()) {
    ImGui::TextColored(kTextDim, "%s", Tr(A_NONE));
    return;
  }
  // The summary and its bar.
  {
    const ImVec2 p = ImGui::GetCursorScreenPos();
    char line[96];
    std::snprintf(line, sizeof(line), "%s", TrDD(A_UNLOCKED_OF, unlocked, int(list.size())).c_str());
    dl->AddText(ImVec2(p.x + pad, p.y), U32(kText), line);
    std::snprintf(line, sizeof(line), "%dG / %dG", earned, total);
    const float gw = ImGui::CalcTextSize(line).x;
    dl->AddText(ImVec2(p.x + width - pad - gw, p.y), U32(kAccent), line);
    const float by = p.y + font * 1.35f, bh = font * 0.32f;
    dl->AddRectFilled(ImVec2(p.x + pad, by), ImVec2(p.x + width - pad, by + bh), U32(kAccentDark), bh * 0.5f);
    const float frac = float(unlocked) / float(list.size());
    if (frac > 0.0f)
      dl->AddRectFilled(ImVec2(p.x + pad, by), ImVec2(p.x + pad + (width - 2.0f * pad) * frac, by + bh), U32(kAccent),
                        bh * 0.5f);
    ImGui::Dummy(ImVec2(width, font * 2.1f));
  }
  const float row_h = font * 2.9f;
  const float icon = row_h - font * 0.6f;
  int& selected = row_[tab_];
  ImGui::BeginChild("##ach", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoScrollbar);
  ImDrawList* cl = ImGui::GetWindowDrawList();
  const float cw = ImGui::GetContentRegionAvail().x;
  for (size_t i = 0; i < list.size(); ++i) {
    const auto& a = list[i];
    const bool got = manager->IsUnlocked(a.id);
    const bool sel = int(i) == selected;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::PushID(int(i));
    ImGui::InvisibleButton("##a", ImVec2(cw, row_h));
    if (ImGui::IsItemClicked() && state_ == State::kOpen)
      selected = int(i);
    if (sel && scroll_to_row_) {
      const int visible = std::max(1, int(ImGui::GetWindowHeight() / row_h + 0.01f));
      const int first = std::clamp(int(i) - visible / 2, 0, std::max(0, int(list.size()) - visible));
      ImGui::SetScrollY(float(first) * row_h);
      scroll_to_row_ = false;
    }
    ImGui::PopID();
    const ImVec2 ra(p.x, p.y + 2.0f), rb(p.x + cw, p.y + row_h - 2.0f);
    if (sel) {
      cl->AddRectFilled(ra, rb, U32(kAccentDark), 6.0f);
      cl->AddRectFilled(ra, ImVec2(ra.x + 5.0f, rb.y), U32(kAccent), 2.0f);
    } else if (got) {
      cl->AddRectFilled(ra, rb, U32(kPanel), 6.0f);
    }
    // The game's own image (its default.xex's), dimmed while locked.
    const ImVec2 ia(p.x + pad * 1.4f, p.y + (row_h - icon) * 0.5f), ib(ia.x + icon, ia.y + icon);
    rex::ui::ImmediateTexture* tex = icons_ ? icons_->GetIcon(a) : nullptr;
    if (tex)
      cl->AddImage(reinterpret_cast<ImTextureID>(tex), ia, ib, ImVec2(0, 0), ImVec2(1, 1),
                   got ? IM_COL32_WHITE : IM_COL32(90, 110, 95, 255));
    else
      cl->AddRect(ia, ib, U32(kAccentDim), 4.0f, 0, 2.0f);
    cl->AddRect(ia, ib, U32(got ? kAccent : kAccentDim), 4.0f, 0, got ? 2.0f : 1.0f);
    const float tx = ib.x + pad;
    const float text_w = p.x + cw - pad - tx;
    char score[16];
    std::snprintf(score, sizeof(score), "%uG", a.gamerscore);
    const float sw = ImGui::CalcTextSize(score).x;
    cl->AddText(ImVec2(p.x + cw - pad - sw, p.y + font * 0.35f), U32(got ? kAccent : kTextDim), score);
    cl->AddText(ImVec2(tx, p.y + font * 0.35f), U32(got ? kText : kTextDim), a.label.c_str());
    const std::string& desc = got ? a.description : a.unachieved_description;
    const char* tag = got ? Tr(A_UNLOCKED) : nullptr;
    const float tw = tag ? TextSize(tag).x + pad : 0.0f;
    cl->AddText(g_text_font, g_text_size, ImVec2(tx, p.y + font * 1.55f), U32(kTextDim, got ? 1.0f : 0.8f), desc.c_str(),
                nullptr, text_w - tw);
    if (tag)
      cl->AddText(g_text_font, g_text_size, ImVec2(p.x + cw - pad - TextSize(tag).x, p.y + font * 1.55f), U32(kAccent), tag);
  }
  ImGui::EndChild();
}

namespace {
// The footer's texts, in the menu's language.
#define kNote Tr(F_NOTE)
#define kKeysList Tr(F_KEYS)
#define kKeysScroll Tr(F_KEYS_SCROLL)

std::string KeysOf(int tab) {
  if (tab == 1)
    return kKeysScroll;
  if ((tab == 0 || tab == 2) && g_game_tab)
    return LiveTabState(tab).keys;
  return kKeysList;
}
}  // namespace

// The chosen row's help (and whether it is the four-core warning).
static const std::string* HelpOf(int tab, const int* rows, const std::vector<GameMenuDialog::Setting>& settings,
                                 const std::vector<GameMenuDialog::Setting>* controls,
                                 const std::vector<GameMenuDialog::Setting>& extra, bool* warning) {
  if (warning)
    *warning = false;
  if (tab == 0 && rows[0] < int(settings.size())) {
    if (warning)
      *warning = settings[size_t(rows[0])].warn || settings[size_t(rows[0])].key == "four_core_mode";
    return &settings[size_t(rows[0])].help;
  }
  if (tab == 2 && g_game_tab) {
    if (rows[tab] >= int(extra.size()))
      return nullptr;
    const GameMenuDialog::Setting& row = extra[size_t(rows[tab])];
    if (warning)
      *warning = row.warn;
    return &row.help;
  }
  if (tab >= 2 && tab < 6 && rows[tab] < int(controls[tab - 2].size()))
    return &controls[tab - 2][size_t(rows[tab])].help;
  return nullptr;
}

// The footer: the chosen row's help, then the * note (the Settings tab) and the buttons, on one line when they fit
// side by side, else on two. Its height is the same on every tab (the window's too): the tallest help of any row, and
// the note's line whether shown or not. Little padding (the user: "get rid of some white space at the bottom").
static std::string HelpText(const GameMenuDialog::Setting& s) {
  return s.help.empty() || s.warning.empty() ? s.help + s.warning : s.help + "\n" + s.warning;
}

float GameMenuDialog::FooterHeight(float width) {
  const float font = ImGui::GetFontSize();
  const float line = g_text_size * 1.3f;
  float help_h = std::max(line, help_height_);
  auto taller = [&](const std::vector<Setting>& rows) {
    for (const Setting& s : rows)
      if (!s.help.empty() || !s.warning.empty())
        help_h = std::max(help_h, TextSize(HelpText(s).c_str(), width - font * 0.6f).y + g_text_size * 0.3f);
  };
  taller(settings_);
  taller(extra_);
  if (!g_game_tab)
    taller(controls_[0]);
  help_height_ = help_h;
  const bool one_line = TextSize(kNote).x + TextSize(KeysOf(0).c_str()).x + font * 1.5f <= width;
  return font * 0.55f + help_h + line * (one_line ? 1.0f : 2.0f);
}

float GameMenuDialog::FooterKeysHeight() const {
  return ImGui::GetFontSize() * 0.55f + g_text_size * 1.3f;
}

void GameMenuDialog::DrawFooter(float height) {
  ImDrawList* dl = ImGui::GetWindowDrawList();
  const float width = ImGui::GetContentRegionAvail().x;
  const float font = ImGui::GetFontSize();
  const float line = g_text_size * 1.3f;
  const ImVec2 p = ImGui::GetCursorScreenPos();
  dl->AddLine(ImVec2(p.x - 4.0f, p.y + font * 0.2f), ImVec2(p.x + width + 4.0f, p.y + font * 0.2f), U32(kAccentDim), 2.0f);
  bool warning = false;
  const std::string* help = HelpOf(tab_, row_, settings_, controls_, extra_, &warning);
  float help_y = p.y + font * 0.45f;
  if (help && !help->empty()) {
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, help_y), U32(warning ? kWarn : kTextDim),
                help->c_str(), nullptr, width - font * 0.6f);
    help_y += TextSize(help->c_str(), width - font * 0.6f).y;
  }
  const Setting* live = LiveTab(tab_) ? &RowsOf(tab_)[size_t(row_[tab_])] : nullptr;
  if (live && !live->warning.empty())
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, help_y), U32(kWarn), live->warning.c_str(),
                nullptr, width - font * 0.6f);
  // The * note and the buttons, at the bottom.
  const std::string keys_text = live && !live->keys.empty() ? live->keys : KeysOf(tab_);
  const char* keys = keys_text.c_str();
  const bool note = tab_ == kSettings &&
                    std::any_of(settings_.begin(), settings_.end(), [](const Setting& s) { return s.restart; });
  const bool one_line = TextSize(kNote).x + TextSize(KeysOf(0).c_str()).x + font * 1.5f <= width;
  const float keys_y = p.y + height - line + (line - g_text_size) * 0.5f;
  dl->AddText(g_text_font, g_text_size, ImVec2(p.x + width - TextSize(keys).x - font * 0.3f, keys_y), U32(kTextDim),
              keys);
  if (note)
    dl->AddText(g_text_font, g_text_size, ImVec2(p.x + font * 0.3f, one_line ? keys_y : keys_y - line), U32(kAccent),
                kNote);
  ImGui::Dummy(ImVec2(width, height));
}

}  // namespace blur
