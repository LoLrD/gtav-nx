#include "gtav_settings.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/filesystem/no_throw.h>
#include <rex/filesystem/rename_rule.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/achievement_manager.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>
#include <system_error>

REXCVAR_DEFINE_BOOL(gtav_settings_file, true, "GTAV",
                    "The pause menu's port settings are read from gtav_settings.ini next to the executable when the "
                    "game starts and saved there when the player changes one. false: the config's values only");
REXCVAR_DEFINE_INT32(gtav_resolution, 504, "GTAV",
                     "Height of the 3D picture in handheld mode, in lines: 432 (768x432), 504 (896x504), 576 "
                     "(1024x576), 648 (1152x648) or 720 (1280x720). Applied when the game starts: it sets "
                     "banjo_renut_render_height_handheld")
    .range(432, 720);
REXCVAR_DEFINE_INT32(gtav_resolution_docked, 720, "GTAV",
                     "Height of the 3D picture in docked mode, in lines: 504 (896x504), 648 (1152x648), 720 "
                     "(1280x720), 900 (1600x900) or 1080 (1920x1080). Applied when the game starts: it sets "
                     "banjo_renut_render_height_docked once the pause menu or gtav_settings.ini has set it, the "
                     "config's banjo_renut_render_height_docked is kept until then")
    .range(360, 1080);
REXCVAR_DEFINE_INT32(gtav_frame_generation, 0, "GTAV",
                     "Frame generation (LSFG): made-up frames fill what the game does not reach of the frame limit "
                     "(gtav_60_fps). 0 off, 3 Performance (the light network, the motion at a quarter of the size), 4 Quality "
                     "(the full network, the motion at half the size). 1 and 2 are what older versions wrote, read as 3 and 4 "
                     "with the limit at 60. Sets renut_lsfg_mode, renut_lsfg_performance and renut_lsfg_flow. Applied at once")
    .range(0, 4);
REXCVAR_DEFINE_BOOL(gtav_60_fps, false, "GTAV",
                    "The pause menu's frame limit, the frames shown a second: false 30, true up to 60, or frame_cap's own "
                    "value when it is above 30. Until the pause menu or gtav_settings.ini has set it, frame_cap decides. "
                    "With frame generation on the game itself stays at 30 either way. Applied at once");
REXCVAR_DECLARE(int32_t, gtav_density);
REXCVAR_DECLARE(int32_t, banjo_renut_render_height_handheld);
REXCVAR_DECLARE(int32_t, banjo_renut_render_height_docked);
#if REX_PLATFORM_SWITCH
REXCVAR_DECLARE(int32_t, renut_lsfg_mode);
REXCVAR_DECLARE(bool, renut_lsfg_performance);
REXCVAR_DECLARE(int32_t, renut_lsfg_flow);
#endif

int BlurFrameCapAsked();
void BlurSetFrameCapLive(int fps);

namespace gtav::settings {

namespace {

constexpr int kGameCap = -2, kHighFps = 60;

void TakeOlderFrameGeneration() {
  constexpr int kOlderPerformance = 1, kOlderQuality = 2;
  const int older = REXCVAR_GET(gtav_frame_generation);
  if (older != kOlderPerformance && older != kOlderQuality) return;
  REXCVAR_SET(gtav_frame_generation, older == kOlderQuality ? kFrameGenerationQuality : kFrameGenerationPerformance);
  rex::cvar::SetFlagByName("gtav_60_fps", "true");
}

constexpr std::string_view kSettings[] = {
    "gtav_resolution",
    "gtav_resolution_docked",
    "gtav_density",
    "banjo_renut_upscale_filter",
    "renut_aa_handheld",
    "renut_aa_docked",
    "gtav_lod_scale",
    "gtav_full_details",
    "gtav_radar_scale",
    "gtav_subtitle_scale",
    "gtav_units",
    "gtav_frame_generation",
    "gtav_60_fps",
    "gtav_chop_trained",
    "gtav_plate",
    "gtav_plate_back",
#if REX_PLATFORM_SWITCH
    "input_gyro",
    "input_gyro_sensitivity",
    "input_rumble_strength",
    "input_xbox_layout",
    "gtav_switch_accept_cancel",
#endif
};

std::filesystem::path Path() { return rex::filesystem::GetExecutableFolder() / "gtav_settings.ini"; }

void Remove(std::filesystem::path path, std::string_view suffix) {
  std::error_code none;
  std::filesystem::remove(path += suffix, none);
}

void FinishCutSave() {
  const std::filesystem::path path = Path();
  if (rex::filesystem::PutBackReplaced(path)) REXLOG_INFO("[settings] a save was cut off: the settings before it are back");
  Remove(path, ".tmp");
  if (rex::filesystem::Exists(path)) Remove(path, rex::filesystem::kReplacedSuffix);
}

void Read() {
  std::ifstream in(Path());
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos || eq + 1 == line.size()) continue;
    const std::string name = line.substr(0, eq), value = line.substr(eq + 1);
    if (std::find(std::begin(kSettings), std::end(kSettings), name) == std::end(kSettings)) continue;
    if (rex::cvar::SetFlagByName(name, value)) REXLOG_INFO("[settings] {} = {} (gtav_settings.ini)", name, value);
  }
}

}  // namespace

void Save() {
  if (!REXCVAR_GET(gtav_settings_file)) return;
  std::string text;
  for (std::string_view name : kSettings) text.append(name).append("=").append(rex::cvar::GetFlagByName(name)).append("\n");
  rex::system::WriteTextFileByTmp(Path(), text, "[settings] gtav_settings.ini");
}

void ApplyFrameGeneration() {
#if REX_PLATFORM_SWITCH
  constexpr int kUpTo60 = 4, kUpTo30 = 5;
  const bool quality = REXCVAR_GET(gtav_frame_generation) == kFrameGenerationQuality;
  REXCVAR_SET(renut_lsfg_performance, !quality);
  REXCVAR_SET(renut_lsfg_flow, quality ? 2 : 4);
  REXCVAR_SET(renut_lsfg_mode, !REXCVAR_GET(gtav_frame_generation) ? 0 : REXCVAR_GET(gtav_60_fps) ? kUpTo60 : kUpTo30);
#endif
}

bool CapWithin30() {
  const int cap = BlurFrameCapAsked();
  return cap < 0 || (cap > 0 && cap <= 30);
}

void ApplyFrameLimit() {
  const bool high = REXCVAR_GET(gtav_60_fps);
  if (high == CapWithin30()) BlurSetFrameCapLive(high ? kHighFps : kGameCap);
}

void Load() {
  if (REXCVAR_GET(gtav_settings_file)) {
    FinishCutSave();
    Read();
  }
  REXCVAR_SET(banjo_renut_render_height_handheld, REXCVAR_GET(gtav_resolution));
  if (rex::cvar::GetFlagSource("gtav_resolution_docked") == rex::cvar::Source::kDefault)
    REXCVAR_SET(gtav_resolution_docked, REXCVAR_GET(banjo_renut_render_height_docked));
  else
    REXCVAR_SET(banjo_renut_render_height_docked, REXCVAR_GET(gtav_resolution_docked));
  TakeOlderFrameGeneration();
  if (rex::cvar::GetFlagSource("gtav_60_fps") == rex::cvar::Source::kDefault)
    REXCVAR_SET(gtav_60_fps, !CapWithin30());
  else
    ApplyFrameLimit();
  ApplyFrameGeneration();
  REXLOG_INFO("[settings] 3D picture {} lines in handheld mode, {} docked, population density {} %",
              REXCVAR_GET(gtav_resolution), REXCVAR_GET(banjo_renut_render_height_docked), REXCVAR_GET(gtav_density));
}

}  // namespace gtav::settings
