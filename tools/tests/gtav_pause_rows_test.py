import pathlib
import re
import subprocess
import sys
import tempfile

import compilers

ROOT = pathlib.Path(__file__).resolve().parents[2]
MENU = ROOT / 'app/src/gtav/menu'
SETTINGS = ROOT / 'app/src/gtav/gtav_settings.cpp'

ROWS = r"""
#include "gtav/menu/menu_xml.h"

#include <cstdio>
#include <string_view>

using namespace gtav::menu;

int g_failures = 0;

void Check(bool ok, const char* what, int row, int value) {
  if (!ok && ++g_failures < 20) std::printf("FAILED: %s (row %d, value %d)\n", what, row, value);
}

Cvars Defaults() {
  Cvars c{};
  c.resolution = 504, c.resolution_docked = 720, c.density = 50, c.upscale_filter = 6, c.aa_mode = 2;
  c.rumble_strength = 100, c.plate_back = 3;
  c.gyro_sensitivity = 1.0, c.draw_distance = 0.75, c.radar_scale = 1.0, c.subtitle_scale = 1.0;
  return c;
}

int Values(int row) {
  switch (row) {
    case 0: return int(kResolutions.size());
    case 1: return int(kDensities.size());
    case 4: return int(kUpscaleFilters.size());
    case 5: return int(kAaModes.size());
    case 10: return int(kRadarScales.size());
    case 11: return int(kSubtitleScales.size());
    case kFrameGenerationRow: return int(kFrameGenerations.size());
    case kButtonsRow: return kButtonLayoutModes;
    case kUnitsRow: return kUnitChoices;
    case kPlateBackRow: return int(kPlateBacks.size());
  }
  return std::string_view(kMenuRows[size_t(row)].option) == "MENU_OPTION_SLIDER" ? 11 : 2;
}

RowValues Shown(const Cvars& c) {
  RowValues shown;
  for (int row = 0; row < int(kMenuRows.size()); ++row) shown[size_t(row)] = ToPref(row, c);
  return shown;
}

int main() {
  for (int frames = 0; frames < 6; ++frames) {
    Cvars start = Defaults();
    start.sixty_fps = frames & 1, start.frame_generation = kFrameGenerations[size_t(frames / 2)];
    const RowValues before = Shown(start);
    for (int row = 0; row < int(kMenuRows.size()); ++row)
      for (int value = 0; value < Values(row); ++value) {
        Cvars c = start;
        FromPref(row, value, c);
        RowValues expected = before;
        expected[size_t(row)] = value;
        Check(Shown(c) == expected, "a chosen value is shown and no other row moves", row, value);
      }
  }
  const RowValues shown = Shown(Defaults());
  Check(shown[5] == 2 && shown[4] == 3 && !shown[kFrameRateRow] && !shown[kFrameGenerationRow], "SMAA, MAKO, 30 and Off are shown by default", 0, 0);
  constexpr std::string_view kAaBefore[] = {"Off", "FXAA", "SMAA"};
  for (int i = 0; i < 3; ++i) Check(kAaBefore[i] == kAaModes[size_t(i)], "the anti-aliasing of before keeps its place", 5, i);
  constexpr int kFiltersBefore[] = {0, 5, 2, 6};
  for (int i = 0; i < 4; ++i) Check(kFiltersBefore[i] == kUpscaleFilters[size_t(i)], "the upscaling of before keeps its place", 4, i);
  std::printf("%zu rows: %s\n", kMenuRows.size(), g_failures ? "FAILED" : "all pass");
  return g_failures != 0;
}
"""

FRAMES = r"""
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

#include <rex/filesystem/no_throw.h>
#include <rex/filesystem/rename_rule.h>

#define REX_PLATFORM_SWITCH 1
#define REXLOG_INFO(...) ((void)0)
#define REXCVAR_GET(name) FLAG_##name
#define REXCVAR_SET(name, value) (FLAG_##name = (value))
#define REXCVAR_DECLARE(type, name) extern type FLAG_##name
#define REXCVAR_DEFINE_BOOL(name, value, ...) bool FLAG_##name = value; Key KEY_##name = Key(#name, FLAG_##name)
#define REXCVAR_DEFINE_INT32(name, value, ...) int32_t FLAG_##name = value; Key KEY_##name = Key(#name, FLAG_##name)

namespace fs = std::filesystem;

fs::path g_folder;

namespace rex::filesystem {
fs::path GetExecutableFolder() { return g_folder; }
}

namespace rex::system {
bool WriteTextFileByTmp(const fs::path& path, const std::string& text, const char*) { return bool(std::ofstream(path) << text); }
}

namespace rex::cvar {
enum class Source { kDefault, kConfig, kRuntime };
struct Flag {
  std::function<bool(std::string_view)> set;
  std::function<std::string()> get;
  Source source = Source::kDefault;
};
std::map<std::string, Flag, std::less<>>& Flags() {
  static std::map<std::string, Flag, std::less<>> flags;
  return flags;
}
bool SetFlagByName(std::string_view name, std::string_view value) {
  const auto it = Flags().find(name);
  if (it == Flags().end() || !it->second.set(value)) return false;
  it->second.source = Source::kRuntime;
  return true;
}
std::string GetFlagByName(std::string_view name) {
  const auto it = Flags().find(name);
  return it == Flags().end() ? "" : it->second.get();
}
Source GetFlagSource(std::string_view name) { return Flags().find(name)->second.source; }
}  // namespace rex::cvar

struct Key {
  Key(const char* name, bool& flag) {
    rex::cvar::Flags()[name] = {[&flag](std::string_view v) { return flag = v == "true" || v == "1", true; },
                                [&flag] { return std::string(flag ? "true" : "false"); }};
  }
  Key(const char* name, int32_t& flag) : name(name) {
    rex::cvar::Flags()[name] = {[&flag](std::string_view v) { return flag = std::stoi(std::string(v)), true; },
                                [&flag] { return std::to_string(flag); }};
  }
  Key range(int low, int high) const {
    auto& set = rex::cvar::Flags()[name].set;
    set = [set, low, high](std::string_view v) { return std::stoi(std::string(v)) >= low && std::stoi(std::string(v)) <= high && set(v); };
    return *this;
  }
  std::string name;
};

int32_t FLAG_gtav_density = 50, FLAG_banjo_renut_render_height_handheld = 504, FLAG_banjo_renut_render_height_docked = 720;
int32_t FLAG_renut_lsfg_mode = 0, FLAG_renut_lsfg_flow = 4;
bool FLAG_renut_lsfg_performance = true;

int g_cap_asked = -1, g_cap_live = -1;
int BlurFrameCapAsked() { return g_cap_live >= 0 ? g_cap_live : g_cap_live == -2 ? -1 : g_cap_asked; }
void BlurSetFrameCapLive(int fps) { g_cap_live = fps; }

@HEADER@

@SETTINGS@

struct State {
  bool sixty;
  int generation;
  bool operator==(const State&) const = default;
};

int g_failures = 0;

void Check(bool ok, const char* what, const std::string& file) {
  if (ok || ++g_failures >= 20) return;
  std::string line = file;
  std::ranges::replace(line, '\n', ' ');
  std::printf("FAILED: %s (%s, frame_cap %d)\n", what, line.c_str(), g_cap_asked);
}

void Forget() {
  FLAG_gtav_frame_generation = 0;
  FLAG_gtav_60_fps = false;
  for (auto& [name, flag] : rex::cvar::Flags()) flag.source = rex::cvar::Source::kDefault;
  FLAG_renut_lsfg_mode = -1;
  g_cap_live = -1;
}

State Start() {
  Forget();
  gtav::settings::Load();
  return {FLAG_gtav_60_fps, FLAG_gtav_frame_generation};
}

void CheckKeys(const State& now, const std::string& file) {
  const bool quality = now.generation == gtav::settings::kFrameGenerationQuality;
  Check(FLAG_gtav_frame_generation == now.generation, "the key holds what was chosen", file);
  Check(FLAG_renut_lsfg_mode == (!now.generation ? 0 : now.sixty ? 4 : 5), "the generator fills up to the limit", file);
  Check(FLAG_renut_lsfg_performance == !quality && FLAG_renut_lsfg_flow == (quality ? 2 : 4), "the network and the size of the motion", file);
  Check(gtav::settings::CapWithin30() == !now.sixty, "the limiter holds the limit", file);
}

int main(int, char** argv) {
  g_folder = argv[1];
  const fs::path path = g_folder / "gtav_settings.ini";
  int files = 0;
  for (int config : {-1, 30, 60})
    for (int generation = -1; generation <= 5; ++generation)
      for (int limit = -1; limit <= 1; ++limit) {
        g_cap_asked = config;
        std::string text;
        if (generation >= 0) text += "gtav_frame_generation=" + std::to_string(generation) + "\n";
        if (limit >= 0) text += std::string("gtav_60_fps=") + (limit ? "true" : "false") + "\n";
        std::ofstream(path) << text;
        const bool older = generation == 1 || generation == 2;
        constexpr int kReadAs[] = {0, 3, 4, 3, 4, 0};
        const State expected{older || (limit < 0 ? config == 60 : limit == 1), generation < 0 ? 0 : kReadAs[generation]};
        const State now = Start();
        Check(now == expected, "the file is read", text);
        CheckKeys(now, text);
        gtav::settings::Save();
        Check(Start() == expected, "a saved file is read the same", text);
        CheckKeys(expected, text);
        ++files;
      }
  g_cap_asked = -1;
  constexpr int kChoices[] = {0, gtav::settings::kFrameGenerationPerformance, gtav::settings::kFrameGenerationQuality};
  for (int from = 0; from < 6; ++from)
    for (int to = 0; to < 6; ++to) {
      Forget();
      for (int step : {from, to}) {
        const State chosen{bool(step & 1), kChoices[step / 2]};
        FLAG_gtav_60_fps = chosen.sixty;
        gtav::settings::ApplyFrameLimit();
        FLAG_gtav_frame_generation = chosen.generation;
        gtav::settings::ApplyFrameGeneration();
        CheckKeys(chosen, "chosen in the menu, " + std::to_string(from) + " to " + std::to_string(to));
      }
    }
  std::printf("%d settings files and 36 changes of the frame rows: %s\n", files, g_failures ? "FAILED" : "all pass");
  return g_failures != 0;
}
"""


def without_includes(path):
    return re.sub(r'(?m)^#(?:include|pragma).*$', '', path.read_text(encoding='utf-8'))


def run(folder, name, source, *more):
    (folder / f'{name}.cpp').write_text(source, encoding='utf-8')
    subprocess.run([compilers.HOST, '-std=c++20', '-O1', '-w', *compilers.STATIC, '-I', str(ROOT / 'app/src'), '-I',
                    str(ROOT / 'sdk/include'), str(folder / f'{name}.cpp'), *more, '-o', str(folder / name)], check=True)
    return subprocess.run([str(folder / name), str(folder)], env=compilers.RUN_ENV).returncode


def main():
    header, menu = ((MENU / name).read_text(encoding='utf-8') for name in ('menu_xml.h', 'game_menu.cpp'))
    problems = []
    for label, values in (('FSR', r'kUpscaleFilters = \{([^}]*)\}'), ('AA', r'kAaModes = \{([^}]*)\}')):
        size, labels = len(re.search(values, header)[1].split(',')), len(re.findall(rf'MakeLabel\("GTAVNX_{label}_\d+"', menu))
        if labels != size:
            problems.append(f'{label}: {size} values, {labels} labels')
    generations = len(re.search(r'kFrameGenerations = \{([^}]*)\}', header)[1].split(','))
    if len(re.findall(r'MakeLabel\("GTAVNX_LSFG_\d+"', menu)) != generations:
        problems.append(f'LSFG: {generations} values')
    prefs = re.findall(r'\{"GTAVNX_\w+", "(PREF_\w+)"', header)
    if not prefs or len(prefs) != len(set(prefs)):
        problems.append('two rows share one place in the game')
    with tempfile.TemporaryDirectory() as folder:
        folder = pathlib.Path(folder)
        if run(folder, 'rows', ROWS, str(MENU / 'menu_xml.cpp'), '-DFMT_HEADER_ONLY', '-I', str(ROOT / 'sdk/thirdparty/fmt/include')):
            problems.append('the rows')
        settings = FRAMES.replace('@HEADER@', without_includes(SETTINGS.with_suffix('.h'))).replace('@SETTINGS@', without_includes(SETTINGS))
        if run(folder, 'frames', settings):
            problems.append('the frame limit and the frame generation')
    for problem in problems:
        print('FAILED:', problem)
    return bool(problems)


if __name__ == '__main__':
    sys.exit(main())
