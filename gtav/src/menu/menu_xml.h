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
  int pref_index;
  const char* option;
  Screen screen;
};

inline constexpr std::array<MenuRow, 13> kMenuRows = {{
    {"GTAVNX_RES", "PREF_MP_CAMERA_ZOOM_ON_FOOT", 41, "MENU_OPTION_DISPLAY_GPS_SPEECH", Screen::kGraphics},
    {"GTAVNX_MSAA", "PREF_MP_CAMERA_ZOOM_IN_VEHICLE", 42, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_FSR", "PREF_MP_CAMERA_ZOOM_ON_BIKE", 43, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_POP", "PREF_MP_CAMERA_ZOOM_IN_BOAT", 44, "MENU_OPTION_SLIDER", Screen::kGraphics},
    {"GTAVNX_LOD", "PREF_MP_CAMERA_ZOOM_IN_AIRCRAFT", 45, "MENU_OPTION_SLIDER", Screen::kGraphics},
    {"GTAVNX_SHADOW", "PREF_MP_CAMERA_ZOOM_IN_HELI", 46, "MENU_OPTION_SLIDER", Screen::kGraphics},
    {"GTAVNX_LAMPS", "PREF_SIXAXIS_HELI", 49, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_REFL", "PREF_SIXAXIS_BIKE", 50, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_GRASS", "PREF_SIXAXIS_BOAT", 51, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_PROC", "PREF_SIXAXIS_RELOAD", 52, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_CARS", "PREF_FACEBOOK_UPDATES", 32, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kGraphics},
    {"GTAVNX_GYRO", "PREF_SIXAXIS_CALIBRATION", 53, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kControls},
    {"GTAVNX_GYRO_SENS", "PREF_SIXAXIS_ACTIVITY", 54, "MENU_OPTION_SLIDER", Screen::kControls},
}};

inline constexpr int kResolutionSteps = 5;

inline constexpr int kLookSpeed = 1;
inline constexpr int kLookGraphics = 2;

struct Look {
  double render_scale, density, pop_range;
  int pop_budget;
  bool ambient_traffic, reverb;
};

inline constexpr Look kSpeedLook = {0.6672, 0.5, 0.8, 1, false, false};
inline constexpr Look kGraphicsLook = {1.0, 1.0, 1.0, 3, true, true};

struct Cvars {
  double render_scale, fsr_sharpness, density, pop_range, lod_scale, shadow_scale;
  int pop_budget;
  bool msaa, ambient_traffic, light_shadows, reflections, grass, procobj, distant_cars;
  int gyro_mode;
  double gyro_sensitivity;
};

using RowValues = std::array<int, kMenuRows.size()>;

int ToPref(int row, const Cvars& c);
void FromPref(int row, int value, Cvars& c);
int ChangedRow(const RowValues& shown, const RowValues& now);
std::optional<uint32_t> ProfileLanguage(std::span<const uint8_t> profile);

std::optional<std::string> PatchPauseMenu(std::string_view xml, bool gyro_rows);

}  // namespace gtav::menu
