#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace gtav::menu {

struct GraphicsRow {
  const char* label;
  const char* pref;
  int pref_index;
  const char* option;
};

inline constexpr std::array<GraphicsRow, 11> kGraphicsRows = {{
    {"GTAVNX_RES", "PREF_MP_CAMERA_ZOOM_ON_FOOT", 41, "MENU_OPTION_DISPLAY_GPS_SPEECH"},
    {"GTAVNX_MSAA", "PREF_MP_CAMERA_ZOOM_IN_VEHICLE", 42, "MENU_OPTION_DISPLAY_ON_OFF"},
    {"GTAVNX_FSR", "PREF_MP_CAMERA_ZOOM_ON_BIKE", 43, "MENU_OPTION_DISPLAY_ON_OFF"},
    {"GTAVNX_POP", "PREF_MP_CAMERA_ZOOM_IN_BOAT", 44, "MENU_OPTION_SLIDER"},
    {"GTAVNX_LOD", "PREF_MP_CAMERA_ZOOM_IN_AIRCRAFT", 45, "MENU_OPTION_SLIDER"},
    {"GTAVNX_SHADOW", "PREF_MP_CAMERA_ZOOM_IN_HELI", 46, "MENU_OPTION_SLIDER"},
    {"GTAVNX_LAMPS", "PREF_SIXAXIS_HELI", 49, "MENU_OPTION_DISPLAY_ON_OFF"},
    {"GTAVNX_REFL", "PREF_SIXAXIS_BIKE", 50, "MENU_OPTION_DISPLAY_ON_OFF"},
    {"GTAVNX_GRASS", "PREF_SIXAXIS_BOAT", 51, "MENU_OPTION_DISPLAY_ON_OFF"},
    {"GTAVNX_PROC", "PREF_SIXAXIS_RELOAD", 52, "MENU_OPTION_DISPLAY_ON_OFF"},
    {"GTAVNX_CARS", "PREF_FACEBOOK_UPDATES", 32, "MENU_OPTION_DISPLAY_ON_OFF"},
}};

inline constexpr int kResolutionSteps = 5;

struct Cvars {
  double render_scale, fsr_sharpness, density, pop_range, lod_scale, shadow_scale;
  int pop_budget;
  bool msaa, ambient_traffic, light_shadows, reflections, grass, procobj, distant_cars;
};

using RowValues = std::array<int, kGraphicsRows.size()>;

int ToPref(int row, const Cvars& c);
void FromPref(int row, int value, Cvars& c);
int ChangedRow(const RowValues& shown, const RowValues& now);
std::optional<uint32_t> ProfileLanguage(std::span<const uint8_t> profile);

std::optional<std::string> PatchPauseMenu(std::string_view xml);

}  // namespace gtav::menu
