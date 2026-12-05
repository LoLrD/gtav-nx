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

inline constexpr std::array<MenuRow, 3> kMenuRows = {{
    {"GTAVNX_MODE", "PREF_MP_CAMERA_ZOOM_ON_FOOT", 41, "MENU_OPTION_DISPLAY_GPS_SPEECH", Screen::kGraphics},
    {"GTAVNX_GYRO", "PREF_SIXAXIS_CALIBRATION", 53, "MENU_OPTION_DISPLAY_ON_OFF", Screen::kControls},
    {"GTAVNX_GYRO_SENS", "PREF_SIXAXIS_ACTIVITY", 54, "MENU_OPTION_SLIDER", Screen::kControls},
}};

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
  int look, gyro_mode;
  double gyro_sensitivity;
};

using RowValues = std::array<int, kMenuRows.size()>;

int ToPref(int row, const Cvars& c);
void FromPref(int row, int value, Cvars& c);
int ChangedRow(const RowValues& shown, const RowValues& now);
std::optional<uint32_t> ProfileLanguage(std::span<const uint8_t> profile);

std::optional<std::string> PatchPauseMenu(std::string_view xml, bool gyro_rows);

}  // namespace gtav::menu
