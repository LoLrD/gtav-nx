#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace gtav::menu {

enum class Screen { kGraphics, kControls };

struct MenuRow {
  const char* label;
  const char* pref;
  const char* option;
  Screen screen;
};

inline constexpr size_t kRumbleRow = 7;
inline constexpr std::array<MenuRow, 8> kMenuRows = {{
    {"GTAVNX_RES", "PREF_MP_CAMERA_ZOOM_ON_FOOT", "MENU_OPTION_DISPLAY_GPS_SPEECH", Screen::kGraphics},
    {"GTAVNX_DENSITY", "PREF_MP_CAMERA_ZOOM_IN_VEHICLE", "MENU_OPTION_DISPLAY_SWHEADSET", Screen::kGraphics},
    {"GTAVNX_GYRO", "PREF_SIXAXIS_CALIBRATION", "MENU_OPTION_DISPLAY_ON_OFF", Screen::kControls},
    {"GTAVNX_GYRO_SENS", "PREF_SIXAXIS_ACTIVITY", "MENU_OPTION_SLIDER", Screen::kControls},
    {"GTAVNX_FSR", "PREF_MP_CAMERA_ZOOM_ON_BIKE", "MENU_OPTION_CONTROLLER_SENSITIVITY", Screen::kGraphics},
    {"GTAVNX_DIST", "PREF_MP_CAMERA_ZOOM_IN_HELI", "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_DETAILS", "PREF_MP_CAMERA_ZOOM_IN_BOAT", "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_RUMBLE_STR", "PREF_SIXAXIS_RELOAD", "MENU_OPTION_SLIDER", Screen::kControls},
}};

inline constexpr std::array<int, 5> kResolutions = {432, 504, 576, 648, 720};
inline constexpr std::array<int, 3> kDensities = {50, 80, 100};
inline constexpr std::array<int, 3> kUpscaleFilters = {0, 5, 2};

struct Cvars {
  int resolution, density, gyro_mode, upscale_filter, full_details, rumble_strength;
  double gyro_sensitivity, draw_distance;
};

using RowValues = std::array<int, kMenuRows.size()>;

int ToPref(int row, const Cvars& c);
void FromPref(int row, int value, Cvars& c);
int ChangedRow(const RowValues& shown, const RowValues& now);
std::optional<uint32_t> ProfileLanguage(std::span<const uint8_t> profile);

std::optional<std::string> PatchPauseMenu(std::string_view xml, bool gyro_rows);

}  // namespace gtav::menu
