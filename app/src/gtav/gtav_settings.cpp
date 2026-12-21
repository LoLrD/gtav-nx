#include "gtav_settings.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/platform.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

REXCVAR_DEFINE_BOOL(gtav_settings_file, true, "GTAV",
                    "The pause menu's port settings are read from gtav_settings.ini next to the executable when the "
                    "game starts and saved there when the player changes one. false: the config's values only");
REXCVAR_DEFINE_INT32(gtav_resolution, 504, "GTAV",
                     "Height of the 3D picture in handheld mode, in lines: 432 (768x432), 504 (896x504), 576 "
                     "(1024x576), 648 (1152x648) or 720 (1280x720). Applied when the game starts: it sets "
                     "banjo_renut_render_height_handheld")
    .range(432, 720);
REXCVAR_DEFINE_BOOL(gtav_dynamic_resolution, false, "GTAV",
                    "Handheld mode: lower the 3D picture's height down to gtav_dynamic_resolution_low while the GPU "
                    "takes longer than banjo_renut_dynamic_gpu_ms a frame; gtav_resolution is the highest. Applied "
                    "when the game starts");
REXCVAR_DEFINE_INT32(gtav_dynamic_resolution_low, 432, "GTAV",
                     "gtav_dynamic_resolution: the lowest height of the 3D picture, in lines (a multiple of 9)")
    .range(360, 720);
REXCVAR_DECLARE(int32_t, gtav_density);
REXCVAR_DECLARE(int32_t, banjo_renut_dynamic_handheld_high);
REXCVAR_DECLARE(int32_t, banjo_renut_dynamic_handheld_low);
REXCVAR_DECLARE(int32_t, banjo_renut_render_height_handheld);

namespace gtav::settings {

namespace {

constexpr std::string_view kSettings[] = {
    "gtav_resolution",
    "gtav_density",
    "banjo_renut_upscale_filter",
    "gtav_lod_scale",
    "gtav_shadow_cascade_scale",
    "gtav_full_details",
#if REX_PLATFORM_SWITCH
    "input_gyro",
    "input_gyro_sensitivity",
#endif
};

std::filesystem::path Path() { return rex::filesystem::GetExecutableFolder() / "gtav_settings.ini"; }

void Read() {
  std::ifstream in(Path());
  std::string line;
  while (std::getline(in, line)) {
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string name = line.substr(0, eq), value = line.substr(eq + 1);
    if (std::find(std::begin(kSettings), std::end(kSettings), name) == std::end(kSettings)) continue;
    if (rex::cvar::SetFlagByName(name, value)) REXLOG_INFO("[settings] {} = {} (gtav_settings.ini)", name, value);
  }
}

}  // namespace

void Save() {
  if (!REXCVAR_GET(gtav_settings_file)) return;
  std::ofstream out(Path());
  for (std::string_view name : kSettings) out << name << '=' << rex::cvar::GetFlagByName(name) << '\n';
}

void Load() {
  if (REXCVAR_GET(gtav_settings_file)) Read();
  REXCVAR_SET(banjo_renut_render_height_handheld, REXCVAR_GET(gtav_resolution));
  if (REXCVAR_GET(gtav_dynamic_resolution) && REXCVAR_GET(gtav_dynamic_resolution_low) < REXCVAR_GET(gtav_resolution)) {
    REXCVAR_SET(banjo_renut_dynamic_handheld_low, REXCVAR_GET(gtav_dynamic_resolution_low));
    REXCVAR_SET(banjo_renut_dynamic_handheld_high, REXCVAR_GET(gtav_resolution));
    rex::cvar::SetFlagByName("banjo_renut_dynamic_resolution_handheld", "true");
    REXLOG_INFO("[settings] dynamic resolution in handheld mode: {} to {} lines",
                REXCVAR_GET(gtav_dynamic_resolution_low), REXCVAR_GET(gtav_resolution));
  }
  REXLOG_INFO("[settings] 3D picture {} lines in handheld mode, population density {} %", REXCVAR_GET(gtav_resolution),
              REXCVAR_GET(gtav_density));
}

}  // namespace gtav::settings
