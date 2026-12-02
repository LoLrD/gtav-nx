#include "menu.h"

#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif
#include "touch_controls.h"
#include "controls.h"
#include "../bug_report.h"
#include "shader_compiler.h"

#include "paths.h"

#include <imgui.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#if defined(__SWITCH__)
#include <rex/input/switch/switch_input_driver.h>
#include <rex/ui/keybinds.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

REXCVAR_DECLARE(std::string, gtav_bench_script);

#if defined(__ANDROID__) || (defined(__APPLE__) && TARGET_OS_IPHONE)
#define GTAV_MENU_PHONE 1
#else
#define GTAV_MENU_PHONE 0
#endif

namespace gtav::native::menu {

namespace {

struct Input {
  enum Type { kMove, kButton, kWheel, kKey } type;
  float x = 0, y = 0;
  int code = 0;
  bool down = false;
};

std::mutex g_input_mutex;
std::vector<Input> g_input;
std::atomic<bool> g_open{false};
bool g_controls_open = false;
std::mutex g_notice_mutex;
std::string g_notice;
std::chrono::steady_clock::time_point g_notice_until{};
double g_notice_seconds = 0;  // counted from the first frame that shows it (boots take a while)
std::string g_last_report;

ImGuiContext* g_context = nullptr;
bool g_font_uploaded = false;
float g_scale = 1.0f;

// Every setting the menu shows, by cvar name. Saved to gtav_settings.ini as name=value.
constexpr const char* kSettings[] = {
    "gtav_fps_limit",
    "gtav_vehicle_30fps",
    "gtav_native_vsync",
    "gtav_native_fps",
    "gtav_native_tile_penumbra_all",
    "gtav_native_async_pipelines",
    "gpu_skip_rendering_lag_ms",
    "gtav_native_exact_cache",
    "gtav_native_texture_recheck_frames",
    "gtav_native_record_workers",
    "gtav_touch_controls",
    "gtav_native_render_scale",
#if !GTAV_MENU_PHONE
    "gtav_fullscreen",
    "mnk_mouse",
    "mnk_sensitivity",
    "audio_force_stereo",
#endif
    "gtav_native_fsr_sharpness",
    "gtav_density",
    "gtav_pop_budget",
    "gtav_pop_range",
    "gtav_ambient_traffic",
    "gtav_lod_scale",
    "gtav_shadow_scale",
    "gtav_reflection_draws",
    "gtav_light_shadows",
    "gtav_light_shadow_draws",
    "gtav_procobj",
    "gtav_grass",
    "gtav_distant_cars",
    "gtav_native_msaa_2x",
    "user_language",
};

std::filesystem::path SettingsPath() { return ExeDir() / "gtav_settings.ini"; }

}  // namespace

void SaveSettings() {
  std::ofstream out(SettingsPath());
  out << "# GTA V native renderer settings (Esc menu). name=value, applied over the command line.\n";
  for (const char* name : kSettings) out << name << '=' << rex::cvar::GetFlagByName(name) << '\n';
}

namespace {

bool GetBool(const char* name) { return rex::cvar::GetFlagByName(name) == "true"; }
void SetBool(const char* name, bool value) { rex::cvar::SetFlagByName(name, value ? "true" : "false"); }

// Presets: the two ends of the trade-off. "Best image" draws everything exactly as soon as it
// appears (new pipelines are built on the spot, a short hitch the first time an effect shows up)
// with the per-pixel sun shadows; "Max performance" keeps the frame moving (new effects are
// skipped for a frame or two while they compile), lets the game skip shadow work per tile and
// lets the emulated GPU trail the game less.
// How far the emulated GPU trails the game's kicks (ms): 6 is the tested value (foliage stopped
// flickering while driving); 2 flickered. 4 is ~10% faster on Windows (88 -> 98 fps running
// around, 10-29) and no worse than 6 in a headless flicker-catch A/B; not yet checked driving.
constexpr const char* kSafeGpuLag = "6";
constexpr const char* kFastGpuLag = "4";

void ApplyPreset(bool best) {
#ifdef __ANDROID__
  // Phones: the per-pixel sun tiles cost no measurable fps (same-run A/B on an Adreno 730), and
  // without them the game's per-tile shortcut shows gray 16x16 blocks at object edges.
  SetBool("gtav_native_tile_penumbra_all", true);
#else
  SetBool("gtav_native_tile_penumbra_all", best);
#endif
  SetBool("gtav_native_async_pipelines", !best);
  rex::cvar::SetFlagByName("gpu_skip_rendering_lag_ms", best ? kSafeGpuLag : kFastGpuLag);
#ifdef __ANDROID__
  // Phones: "Best image" is also the steady one, locked at 30 fps with vsync (sustained play heats
  // the phone less and throttles later); "Max performance" runs uncapped.
  rex::cvar::SetFlagByName("gtav_fps_limit", best ? "30" : "0");
  SetBool("gtav_native_vsync", best);
#else
  if (!best) {
    rex::cvar::SetFlagByName("gtav_fps_limit", "0");
    SetBool("gtav_native_vsync", false);
  }
#endif
  SaveSettings();
}

void EnsureContext(uint32_t h) {
  if (g_context) return;
  IMGUI_CHECKVERSION();
  ImGuiContext* previous = ImGui::GetCurrentContext();
  g_context = ImGui::CreateContext();
  ImGui::SetCurrentContext(g_context);
  ImGuiIO& io = ImGui::GetIO();
  io.IniFilename = nullptr;
  io.LogFilename = nullptr;
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  g_scale = std::max(1.0f, float(h) / 720.0f);
#if defined(__APPLE__) && TARGET_OS_IPHONE
  g_scale *= 1.6f;  // a 5.4-inch screen driven by fingers: larger text and controls
#endif
  ImFontConfig font;
  font.SizePixels = 15.0f * g_scale;
  io.Fonts->AddFontDefault(&font);
  ImGui::StyleColorsDark();
  ImGuiStyle& style = ImGui::GetStyle();
  style.WindowRounding = 6.0f;
  style.FrameRounding = 4.0f;
  style.ScaleAllSizes(g_scale);
  if (previous) ImGui::SetCurrentContext(previous);
}

void Push(const Input& in) {
  if (!g_open) return;
  std::lock_guard lock(g_input_mutex);
  if (g_input.size() < 1024) g_input.push_back(in);
}

ImGuiKey ToImGui(Key key) {
  switch (key) {
    case Key::kUp: return ImGuiKey_UpArrow;
    case Key::kDown: return ImGuiKey_DownArrow;
    case Key::kLeft: return ImGuiKey_LeftArrow;
    case Key::kRight: return ImGuiKey_RightArrow;
    case Key::kEnter: return ImGuiKey_Enter;
    case Key::kSpace: return ImGuiKey_Space;
    case Key::kTab: return ImGuiKey_Tab;
  }
  return ImGuiKey_None;
}

void Build(uint32_t fps, double frame_ms) {
#if defined(__APPLE__) && TARGET_OS_IPHONE
  // Centred: the screen's sides are under the rounded corners and the notch.
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
#else
  ImGui::SetNextWindowPos(ImVec2(40.0f * g_scale, 40.0f * g_scale), ImGuiCond_FirstUseEver);
#endif
  ImGui::SetNextWindowSize(ImVec2(520.0f * g_scale, 0.0f), ImGuiCond_FirstUseEver);
  bool open = true;
  if (!ImGui::Begin("Settings (F1 / Esc / B to close)", &open, ImGuiWindowFlags_NoCollapse)) {
    ImGui::End();
    return;
  }
  ImGui::Text("%u fps  (%.1f ms per frame)", fps, frame_ms);
  ImGui::Separator();

  ImGui::TextUnformatted("Preset");
  if (ImGui::Button("Best image")) ApplyPreset(true);
  ImGui::SameLine();
  if (ImGui::Button("Max performance")) ApplyPreset(false);
  ImGui::TextDisabled("Compare the fps above after switching.");
  ImGui::Separator();

  bool changed = false;
  int limit = std::atoi(rex::cvar::GetFlagByName("gtav_fps_limit").c_str());
  int choice = limit == 30 ? 0 : limit == 60 ? 1 : limit <= 0 ? 2 : 3;
  const char* limits[] = {"30 (the game's own limiter)", "60", "Uncapped", "Custom (command line)"};
  ImGui::SetNextItemWidth(260.0f * g_scale);
  if (ImGui::Combo("Frame rate limit", &choice, limits, choice == 3 ? 4 : 3) && choice < 3) {
    rex::cvar::SetFlagByName("gtav_fps_limit", choice == 0 ? "30" : choice == 1 ? "60" : "0");
    changed = true;
  }

  auto check = [&](const char* label, const char* name, const char* help) {
    bool v = GetBool(name);
    if (ImGui::Checkbox(label, &v)) {
      SetBool(name, v);
      changed = true;
    }
    if (help && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", help);
  };
#if !GTAV_MENU_PHONE
  check("Fullscreen", "gtav_fullscreen", "Borderless fullscreen at the desktop resolution. F11 or Alt+Enter also toggle it.");
  {
    // The game renders at 1280x720 on the Xbox; the native renderer can draw its 3D passes at a
    // multiple of that. Read once at start (render targets are made at that size).
    static const double kScales[] = {0.75, 1.0, 1.5, 2.0};
    static const char* kNames[] = {"960x540 (faster)", "1280x720 (Xbox)", "1920x1080", "2560x1440"};
    static const double started = std::atof(rex::cvar::GetFlagByName("gtav_native_render_scale").c_str());
    const double now = std::atof(rex::cvar::GetFlagByName("gtav_native_render_scale").c_str());
    int choice = 1;
    for (int i = 0; i < 4; i++)
      if (std::abs(now - kScales[i]) < 0.01) choice = i;
    ImGui::SetNextItemWidth(260.0f * g_scale);
    if (ImGui::Combo("Resolution", &choice, kNames, 4)) {
      rex::cvar::SetFlagByName("gtav_native_render_scale", std::to_string(kScales[choice]));
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("3D rendering resolution (the HUD and menus stay at the game's own size).\n"
                        "Takes effect the next time the game starts.");
    if (std::abs(now - started) > 0.01) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Restart the game to apply the new resolution.");
  }
#endif
  check("30 fps in vehicles (Xbox handling)", "gtav_vehicle_30fps",
        "Driving and flying are tuned for the Xbox's 30 fps: above it steering and handling get too fast.\n"
        "On: vehicles run at 30 fps, on foot the limit above applies.");
  check("VSync", "gtav_native_vsync", "Wait for the display refresh: no tearing, fps capped at the refresh rate.");
  check("FPS counter", "gtav_native_fps", "Frames per second in the top-left corner.");
  ImGui::Separator();
  ImGui::TextUnformatted("Accuracy");
  check("Per-pixel sun shadows", "gtav_native_tile_penumbra_all",
        "On: every screen tile computes sun shadows per pixel (no blocky shadows or car reflections).\n"
        "Off: the game's own per-tile shortcut, which goes blocky on this renderer (gray 16x16 blocks).");
  check("Compile new effects in the background", "gtav_native_async_pipelines",
        "On: no hitch when a new effect first appears; it is skipped for a frame or two instead.\n"
        "Off: it is drawn from its first frame, with a short hitch while it is built.");
  {
    bool fast = std::atoi(rex::cvar::GetFlagByName("gpu_skip_rendering_lag_ms").c_str()) < std::atoi(kSafeGpuLag);
    if (ImGui::Checkbox("Low GPU latency", &fast)) {
      rex::cvar::SetFlagByName("gpu_skip_rendering_lag_ms", fast ? kFastGpuLag : kSafeGpuLag);
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("On: the emulated GPU trails the game by 2 ms instead of 6 (about 20%% more fps).\n"
                        "Off: the tested setting; with On, watch foliage and distant meshes while driving.");
  }
  {
    // --gtav_native_record_workers (docs/HANDOFF_MT_RENDERER_2026-11-22.md). Live.
    int workers = std::atoi(rex::cvar::GetFlagByName("gtav_native_record_workers").c_str());
    workers = workers < 0 ? 0 : workers > 3 ? 3 : workers;
    const char* names[] = {"Off", "1", "2", "3"};
    ImGui::SetNextItemWidth(120.0f * g_scale);
    if (ImGui::Combo("Record threads (experimental)", &workers, names, 4)) {
      rex::cvar::SetFlagByName("gtav_native_record_workers", std::to_string(workers));
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Extra threads that turn each frame into GPU commands next to the renderer's own.\n"
                        "More fps where the renderer limits the frame rate (many draws, fast CPU);\n"
                        "none, or slightly less, where the game itself is the limit (phones).");
  }
  ImGui::Separator();
  ImGui::TextUnformatted("Textures");
  check("Exact texture checks", "gtav_native_exact_cache",
        "On: every texture is fully re-checked each frame: no stale gray blocks, but more CPU time.\n"
        "Off: large textures are spot-checked between full checks (faster).");
  {
    int frames = std::atoi(rex::cvar::GetFlagByName("gtav_native_texture_recheck_frames").c_str());
    ImGui::SetNextItemWidth(200.0f * g_scale);
    if (ImGui::SliderInt("Full re-check every N frames", &frames, 1, 30)) {
      rex::cvar::SetFlagByName("gtav_native_texture_recheck_frames", std::to_string(frames));
      changed = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Lower: textures the game streams in show up sooner (fewer gray blocks), more CPU.");
  }
#if !GTAV_MENU_PHONE
  ImGui::Separator();
  ImGui::TextUnformatted("Keyboard and mouse");
  if (ImGui::Button("Controls (keys, mouse, controller)...")) g_controls_open = true;
  check("Mouse look", "mnk_mouse",
        "The mouse turns the camera (right stick); the pointer is locked to the game window.\n"
        "F1 (this menu) releases it.");
  {
    float sens = float(std::atof(rex::cvar::GetFlagByName("mnk_sensitivity").c_str()));
    ImGui::SetNextItemWidth(200.0f * g_scale);
    if (ImGui::SliderFloat("Mouse sensitivity", &sens, 0.1f, 5.0f, "%.2f")) {
      rex::cvar::SetFlagByName("mnk_sensitivity", std::to_string(sens));
      changed = true;
    }
  }
  ImGui::TextDisabled("GTA V PC default keys: they switch with what you do (on foot, driving,\n"
                      "flying, parachute, pause menu). Mouse wheel / 1-9: weapons, F5-F7: characters.\n"
                      "F1 opens this menu, Esc is the game's pause.");
  ImGui::Separator();
  ImGui::TextUnformatted("Sound");
  check("Stereo mix", "audio_force_stereo",
        "On: the game's 5.1 mix is folded to stereo here (dialogue from the centre channel kept).\n"
        "Off: 5.1 goes to the device when it reports more than 2 channels (real surround systems).\n"
        "Takes effect the next time the game starts.");
#endif
  ImGui::Separator();
  {
    // The console language (XGetLanguage): the game's text and menus. Read when the game starts.
    static const char* kLanguages[] = {"English", "Japanese", "German", "French", "Spanish", "Italian", "Korean",
                                       "Chinese (Traditional)", "Portuguese", "Chinese (Simplified)", "Polish",
                                       "Russian"};
    static const int started = std::atoi(rex::cvar::GetFlagByName("user_language").c_str());
    const int now = std::atoi(rex::cvar::GetFlagByName("user_language").c_str());
    int choice = now >= 1 && now <= 12 ? now - 1 : 0;
    ImGui::SetNextItemWidth(260.0f * g_scale);
    if (ImGui::Combo("Language", &choice, kLanguages, 12)) {
      rex::cvar::SetFlagByName("user_language", std::to_string(choice + 1));
      changed = true;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Text and menus (speech stays English). Applied at the next start.");
    if (now != started) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Restart the game to apply the new language.");
  }
  ImGui::Separator();
  {
    // What the renderer has: shaders the game made, which have SPIR-V, which failed or are missing.
    static ShaderStats stats;
    static int refresh = 0;
    if (refresh-- <= 0) stats = GetShaderStats(), refresh = 30;
    const size_t bad = stats.failed.size() + stats.missing_at_draw.size();
    if (ImGui::CollapsingHeader(bad ? "Shaders (some missing)###shaders" : "Shaders###shaders")) {
      ImGui::Text("%u of %u game shaders ready", stats.ready, stats.created);
      if (stats.pending) ImGui::Text("%u being prepared now", stats.pending);
      ImGui::Text("%u translated on this computer this run", stats.compiled_this_run);
      if (!stats.can_compile)
        ImGui::TextWrapped("This device cannot translate shaders: missing ones are saved for the PC "
                           "(rebuild the phone package there).");
      auto list = [&](const char* title, const std::vector<std::string>& names, const char* help) {
        if (names.empty()) return;
        if (ImGui::TreeNode(title, "%s: %zu", title, names.size())) {
          ImGui::TextDisabled("%s", help);
          for (const auto& n : names) ImGui::BulletText("%s", n.c_str());
          ImGui::TreePop();
        }
      };
      list("Failed to translate", stats.failed, "Draws using these are skipped. Please send a bug report.");
      list("Drawn without a shader", stats.missing_at_draw,
           "The game drew with these before they were ready (or they failed): objects can be missing.");
      if (!bad) ImGui::TextDisabled("Nothing missing.");
    }
  }
  ImGui::Separator();
  ImGui::TextUnformatted("Problems?");
  if (ImGui::Button("Create bug report")) {
    g_last_report = gtav::bug_report::Create("settings menu");
    if (!g_last_report.empty()) gtav::bug_report::ShowInFolder(g_last_report);
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Zips the game log, crash info, your settings and system info into one file.\n"
                      "Attach it to an issue on github.com/andrewnakas/gtav-recomp/issues.");
  if (!g_last_report.empty()) ImGui::TextWrapped("Saved: %s", g_last_report.c_str());
  ImGui::Separator();
  check("Touch controls", "gtav_touch_controls", "The on-screen gamepad (hidden while a controller is connected).");
  ImGui::TextDisabled("Controller: RB + Back opens/closes this menu; D-pad + A to change, B to close.");
  if (changed) SaveSettings();
  ImGui::End();
#if !GTAV_MENU_PHONE
  if (g_controls_open) controls::DrawWindow(&g_controls_open, g_scale);
#endif
  if (!open) g_open = false;
}

#if defined(__SWITCH__)
constexpr double kSwitchScales[] = {1.0, 0.8, 0.7, 0.6, 0.5};
constexpr const char* kSwitchResolutions[] = {"1280x720", "1024x576", "896x504", "768x432", "640x360"};

struct Population {
  const char* name;
  double density;
  int budget;
  double range;
  bool traffic;
};
constexpr Population kPopulations[] = {
    {"30 %", 0.3, 1, 0.8, false}, {"50 %", 0.5, 3, 1.0, true}, {"70 %", 0.7, 3, 1.0, true}, {"100 %", 1.0, 3, 1.0, true}};

struct SwitchChoices {
  int resolution = 4;
  int population = 0;
  bool sharpen = false;
  bool reflections = false;
  bool lamp_shadows = false;
  bool world_details = false;
  bool msaa = false;
};

constexpr int kSwitchRows = 7;
SwitchChoices g_switch;
int g_switch_row = 0;
bool g_switch_shown = false;

double GetDouble(const char* name) { return std::atof(rex::cvar::GetFlagByName(name).c_str()); }

template <size_t N>
int Nearest(const double (&values)[N], double value) {
  int best = 0;
  for (int i = 1; i < int(N); ++i)
    if (std::abs(values[i] - value) < std::abs(values[best] - value)) best = i;
  return best;
}

SwitchChoices CurrentSwitch() {
  SwitchChoices c;
  c.resolution = Nearest(kSwitchScales, GetDouble("gtav_native_render_scale"));
  double densities[std::size(kPopulations)];
  for (size_t i = 0; i < std::size(kPopulations); ++i) densities[i] = kPopulations[i].density;
  c.population = Nearest(densities, GetDouble("gtav_density"));
  c.sharpen = GetDouble("gtav_native_fsr_sharpness") >= 0.0;
  c.reflections = GetBool("gtav_reflection_draws");
  c.lamp_shadows = GetBool("gtav_light_shadows") && GetBool("gtav_light_shadow_draws");
  c.world_details = GetBool("gtav_procobj") && GetBool("gtav_grass") && GetBool("gtav_distant_cars");
  c.msaa = GetBool("gtav_native_msaa_2x");
  return c;
}

void ApplySwitch(const SwitchChoices& c) {
  rex::cvar::SetFlagByName("gtav_native_render_scale", std::to_string(kSwitchScales[c.resolution]));
  rex::cvar::SetFlagByName("gtav_native_fsr_sharpness", c.sharpen ? "0.25" : "-1");
  const Population& p = kPopulations[c.population];
  rex::cvar::SetFlagByName("gtav_density", std::to_string(p.density));
  rex::cvar::SetFlagByName("gtav_pop_budget", std::to_string(p.budget));
  rex::cvar::SetFlagByName("gtav_pop_range", std::to_string(p.range));
  SetBool("gtav_ambient_traffic", p.traffic);
  SetBool("gtav_reflection_draws", c.reflections);
  SetBool("gtav_light_shadows", c.lamp_shadows);
  SetBool("gtav_light_shadow_draws", c.lamp_shadows);
  SetBool("gtav_procobj", c.world_details);
  SetBool("gtav_grass", c.world_details);
  SetBool("gtav_distant_cars", c.world_details);
  SetBool("gtav_native_msaa_2x", c.msaa);
}

bool SwitchMenuInput(uint32_t pressed) {
  if (!g_open) return false;
  using namespace rex::input::nx;
  auto tap = [](Key key) {
    OnKey(key, true);
    OnKey(key, false);
  };
  if (pressed & kAppMenuUp) tap(Key::kUp);
  if (pressed & kAppMenuDown) tap(Key::kDown);
  if (pressed & kAppMenuLeft) tap(Key::kLeft);
  if (pressed & kAppMenuRight) tap(Key::kRight);
  if (pressed & kAppMenuAccept) tap(Key::kEnter);
  if (pressed & kAppMenuBack) g_open = false;
  return true;
}

int Wrapped(int value, int count) { return (value % count + count) % count; }

void BuildSwitch() {
  if (!g_switch_shown) {
    g_switch = CurrentSwitch();
    g_switch_row = 0;
    g_switch_shown = true;
  }
  if (ImGui::IsKeyPressed(ImGuiKey_UpArrow, true)) g_switch_row = Wrapped(g_switch_row - 1, kSwitchRows);
  if (ImGui::IsKeyPressed(ImGuiKey_DownArrow, true)) g_switch_row = Wrapped(g_switch_row + 1, kSwitchRows);
  const int step = ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true) ? -1 : ImGui::IsKeyPressed(ImGuiKey_RightArrow, true) ? 1 : 0;
  SwitchChoices& c = g_switch;
  if (step) {
    switch (g_switch_row) {
      case 0: c.resolution = Wrapped(c.resolution + step, int(std::size(kSwitchScales))); break;
      case 1: c.sharpen = !c.sharpen; break;
      case 2: c.population = Wrapped(c.population + step, int(std::size(kPopulations))); break;
      case 3: c.reflections = !c.reflections; break;
      case 4: c.lamp_shadows = !c.lamp_shadows; break;
      case 5: c.world_details = !c.world_details; break;
      default: c.msaa = !c.msaa; break;
    }
  }
  auto on_off = [](bool v) { return v ? "On" : "Off"; };
  const char* labels[kSwitchRows] = {"Scene resolution *", "FSR sharpening", "Population", "Reflections",
                                     "Lamp shadows",       "World details *", "MSAA 2x *"};
  const char* values[kSwitchRows] = {kSwitchResolutions[c.resolution], on_off(c.sharpen),
                                     kPopulations[c.population].name,  on_off(c.reflections),
                                     on_off(c.lamp_shadows),           on_off(c.world_details),
                                     on_off(c.msaa)};
  constexpr float kFontScale = 1.4f;
  const ImVec2 display = ImGui::GetIO().DisplaySize;
  ImGui::SetNextWindowPos(ImVec2(display.x * 0.5f, display.y * 0.5f), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
  ImGui::SetNextWindowSize(ImVec2(560.0f * kFontScale * g_scale, 0.0f));
  ImGui::Begin("GTA V settings", nullptr,
               ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
  ImGui::SetWindowFontScale(kFontScale);
  for (int i = 0; i < kSwitchRows; ++i) {
    const bool selected = i == g_switch_row;
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(selected ? ImGuiCol_Text : ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(selected ? ">" : " ");
    ImGui::SameLine(26.0f * kFontScale * g_scale);
    ImGui::TextUnformatted(labels[i]);
    ImGui::SameLine(300.0f * kFontScale * g_scale);
    ImGui::Text("< %s >", values[i]);
    ImGui::PopStyleColor();
  }
  ImGui::Separator();
  ImGui::TextWrapped("* applies at the next start.");
  ImGui::Separator();
  ImGui::TextUnformatted("Up/Down choose   Left/Right change   A save   B close");
  ImGui::End();
  if (ImGui::IsKeyPressed(ImGuiKey_Enter, false)) {
    ApplySwitch(c);
    SaveSettings();
    g_open = false;
  }
}
#endif

}  // namespace

void OnEscape() {
  bool was_open = g_open.exchange(!g_open.load());
  if (!was_open) {
    std::lock_guard lock(g_input_mutex);
    g_input.clear();
  }
}
bool IsOpen() { return g_open.load(); }
void ToggleFullscreen() {
  SetBool("gtav_fullscreen", !GetBool("gtav_fullscreen"));
  if (!std::getenv("GTAV_IGNORE_SETTINGS")) SaveSettings();
}
void OnMouseMove(float x, float y) { Push({Input::kMove, x, y}); }
void OnMouseButton(int button, bool down) { Push({Input::kButton, 0, 0, button, down}); }
void OnMouseWheel(float dy) { Push({Input::kWheel, 0, dy}); }
void OnKey(Key key, bool down) { Push({Input::kKey, 0, 0, int(key), down}); }

void TestSet(const std::string& name, const std::string& value) {
  REXLOG_INFO("[native] menu test: {} = {}", name, value);
  rex::cvar::SetFlagByName(name, value);
  if (std::getenv("GTAV_IGNORE_SETTINGS")) return;  // benchmark runs leave gtav_settings.ini alone
  SaveSettings();
  REXLOG_INFO("[native] menu test: saved");
}

// One line with the values the run actually uses (command line + ini), so a log is reproducible.
static void LogEffectiveSettings(bool ini_ignored) {
  std::string all;
  for (const char* name : kSettings) all += fmt::format(" {}={}", name, rex::cvar::GetFlagByName(name));
  REXLOG_INFO("[native] settings{}:{}", ini_ignored ? " (gtav_settings.ini ignored)" : "", all);
}

void LoadSettings() {
#if defined(__SWITCH__)
  static bool registered = false;
  if (!registered) {
    registered = true;
    rex::input::nx::SetAppMenuInput(&SwitchMenuInput);
    rex::ui::RegisterBind("bind_gtav_menu", "F8", "Toggle the settings menu", [] { OnEscape(); });
  }
#endif
  // GTAV_IGNORE_SETTINGS=1: command-line settings only (benchmark runs).
  if (std::getenv("GTAV_IGNORE_SETTINGS") || !REXCVAR_GET(gtav_bench_script).empty()) {
    LogEffectiveSettings(true);
    return;
  }
  std::ifstream in(SettingsPath());
  if (in) {
    std::string line;
    while (std::getline(in, line)) {
      if (line.empty() || line[0] == '#') continue;
      auto eq = line.find('=');
      if (eq == std::string::npos) continue;
      std::string name = line.substr(0, eq), value = line.substr(eq + 1);
      if (std::find_if(std::begin(kSettings), std::end(kSettings), [&](const char* s) { return name == s; }) ==
          std::end(kSettings))
        continue;
      if (rex::cvar::SetFlagByName(name, value)) REXLOG_INFO("[native] setting {} = {} (gtav_settings.ini)", name, value);
    }
  }
  LogEffectiveSettings(false);
}

void SetNotice(const std::string& text, double seconds) {
  std::lock_guard lock(g_notice_mutex);
  g_notice = text;
  g_notice_seconds = seconds;
  g_notice_until = {};
}

ImDrawData* Frame(uint32_t w, uint32_t h, uint32_t fps, double frame_ms, uint32_t pending_shaders) {
  const bool touch_overlay = touch::Visible();
  std::string notice;
  {
    std::lock_guard lock(g_notice_mutex);
    const auto now = std::chrono::steady_clock::now();
    if (g_notice_seconds > 0) {
      g_notice_until = now + std::chrono::milliseconds(int64_t(g_notice_seconds * 1000));
      g_notice_seconds = 0;
      REXLOG_INFO("[native] on-screen notice shown: {}", g_notice);
    }
    if (now < g_notice_until) notice = g_notice;
  }
  if (!g_open && !touch_overlay && !pending_shaders && notice.empty()) return nullptr;
  EnsureContext(h);
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(g_context);
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(float(w), float(h));
  io.DeltaTime = 1.0f / 60.0f;
  {
    std::lock_guard lock(g_input_mutex);
    for (const auto& in : g_input) {
      switch (in.type) {
        case Input::kMove: io.AddMousePosEvent(in.x, in.y); break;
        case Input::kButton: io.AddMouseButtonEvent(in.code, in.down); break;
        case Input::kWheel: io.AddMouseWheelEvent(0.0f, in.y); break;
        case Input::kKey: io.AddKeyEvent(ToImGui(Key(in.code)), in.down); break;
      }
    }
    g_input.clear();
  }
  if (!g_font_uploaded) {  // legacy atlas: the backend uploads it before the first draw
    unsigned char* pixels;
    int fw, fh;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &fw, &fh);
  }
  ImGui::NewFrame();
#if defined(__SWITCH__)
  if (g_open) BuildSwitch();
  g_switch_shown = g_switch_shown && g_open;
#else
  if (g_open) Build(fps, frame_ms);
#endif
  if (touch_overlay) touch::Draw(ImGui::GetForegroundDrawList(), float(w), float(h));
  if (!notice.empty()) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float pad = 10.0f * g_scale;
    const ImVec2 size = ImGui::CalcTextSize(notice.c_str());
    const ImVec2 at((float(w) - size.x) * 0.5f, float(h) - size.y - 6 * pad);
    dl->AddRectFilled(ImVec2(at.x - pad, at.y - pad), ImVec2(at.x + size.x + pad, at.y + size.y + pad),
                      IM_COL32(0, 0, 0, 200), 6.0f * g_scale);
    dl->AddText(at, IM_COL32(255, 220, 120, 255), notice.c_str());
  }
  if (pending_shaders) {
    // First launch: the game's shaders are translated on this machine while it boots; the picture
    // can stay dark until they are done. Later launches reuse them.
    char text[128];
    std::snprintf(text, sizeof(text), "Preparing shaders: %u left (first launch only)", pending_shaders);
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const ImVec2 size = ImGui::CalcTextSize(text);
    const float pad = 8.0f * g_scale;
    const ImVec2 at(float(w) - size.x - 3 * pad, 3 * pad);
    dl->AddRectFilled(ImVec2(at.x - pad, at.y - pad), ImVec2(at.x + size.x + pad, at.y + size.y + pad),
                      IM_COL32(0, 0, 0, 170), 4.0f * g_scale);
    dl->AddText(at, IM_COL32(255, 255, 255, 255), text);
  }
  ImGui::Render();
  ImDrawData* data = ImGui::GetDrawData();
  if (previous && previous != g_context) ImGui::SetCurrentContext(previous);
  return data;
}

bool TakeFontAtlas(const uint8_t** pixels, int* width, int* height) {
  if (g_font_uploaded || !g_context) return false;
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(g_context);
  unsigned char* p;
  ImGui::GetIO().Fonts->GetTexDataAsRGBA32(&p, width, height);
  *pixels = p;
  if (previous && previous != g_context) ImGui::SetCurrentContext(previous);
  return true;
}

void SetFontTexture(uint32_t descriptor) {
  ImGuiContext* previous = ImGui::GetCurrentContext();
  ImGui::SetCurrentContext(g_context);
  ImGui::GetIO().Fonts->SetTexID(ImTextureID(descriptor));
  g_font_uploaded = true;
  if (previous && previous != g_context) ImGui::SetCurrentContext(previous);
}

}  // namespace gtav::native::menu
