#include "menu_xml.h"

#include <fmt/format.h>

#include <algorithm>
#include <cmath>

namespace gtav::menu {

namespace {

size_t FindOnce(std::string_view text, std::string_view what, size_t from = 0) {
  const size_t at = text.find(what, from);
  if (at == std::string_view::npos || text.find(what, at + 1) != std::string_view::npos) return std::string_view::npos;
  return at;
}

bool ReplaceBetween(std::string& text, size_t from, std::string_view open, std::string_view close,
                    const std::string& body) {
  const size_t start = text.find(open, from);
  if (start == std::string::npos) return false;
  const size_t inner = start + open.size();
  const size_t end = text.find(close, inner);
  if (end == std::string::npos) return false;
  text.replace(inner, end - inner, body);
  return true;
}

bool RemoveOnlineTabs(std::string& text) {
  constexpr std::string_view kHeader = "<MenuScreen>MENU_UNIQUE_ID_HEADER</MenuScreen>";
  constexpr std::string_view kTabs[] = {"<MenuUniqueId>MENU_UNIQUE_ID_MISSION_CREATOR</MenuUniqueId>",
                                        "<MenuUniqueId>MENU_UNIQUE_ID_FRIENDS</MenuUniqueId>",
                                        "<MenuUniqueId>MENU_UNIQUE_ID_GALLERY</MenuUniqueId>",
                                        "<MenuUniqueId>MENU_UNIQUE_ID_STORE</MenuUniqueId>"};
  constexpr std::string_view kItemEnd = "</Item>";
  const size_t header = FindOnce(text, kHeader);
  if (header == std::string::npos) return false;
  for (std::string_view tab : kTabs) {
    const size_t items_end = text.find("</MenuItems>", header);
    const size_t at = text.find(tab, header);
    if (items_end == std::string::npos || at == std::string::npos || at > items_end) return false;
    const size_t start = text.rfind("<Item>", at);
    const size_t end = text.find(kItemEnd, at) + kItemEnd.size();
    text.erase(start, end - start);
  }
  return true;
}

std::string RowItem(const MenuRow& row) {
  return fmt::format(
      "<Item> <cTextId>{}</cTextId> <MenuAction>MENU_OPTION_ACTION_PREF_CHANGE</MenuAction> "
      "<MenuPref>{}</MenuPref> <MenuOption>{}</MenuOption> <MenuUniqueId>MENU_UNIQUE_ID_SETTINGS_LIST</MenuUniqueId> "
      "</Item>",
      row.label, row.pref, row.option);
}

std::string GraphicsItems() {
  std::string items = "\n";
  for (const MenuRow& row : kMenuRows)
    if (row.screen == Screen::kGraphics) items += "\t\t\t\t" + RowItem(row) + "\n";
  items += "\t\t\t\t<Item> <cTextId>MO_RDF</cTextId> <MenuAction>MENU_OPTION_ACTION_TRIGGER</MenuAction> "
           "<MenuUniqueIdHash>RESTORE_DEFAULTS_GTAVNX_GRAPHICS</MenuUniqueIdHash> </Item>\n\t\t\t";
  return items;
}

std::string ControlItems() {
  std::string items;
  for (const MenuRow& row : kMenuRows)
    if (row.screen == Screen::kControls) items += RowItem(row) + "\n\t\t\t\t";
  return items;
}

std::string ResolutionValues() {
  std::string values = "\n";
  for (int i = 0; i < kResolutionSteps; ++i)
    values += fmt::format("\t\t\t\t<Item> <cTextId>GTAVNX_RES_{}</cTextId> </Item>\n", i);
  return values + "\t\t\t";
}

constexpr std::array<double, kResolutionSteps> kResolutionScales = {0.5, 0.6, 0.7, 0.8, 1.0};
constexpr int kSliderTop = 10;

double PopulationDensity(int value) { return value == 0 ? 0.05 : 0.1 * value; }
double SliderScale(int value) { return 0.5 + 0.05 * value; }
double GyroSensitivity(int value) { return std::pow(2.0, 0.4 * (value - 5)); }

template <typename F>
int NearestStep(int count, double target, F step) {
  int best = 0;
  for (int i = 1; i < count; ++i)
    if (std::abs(step(i) - target) < std::abs(step(best) - target)) best = i;
  return best;
}

}  // namespace

std::optional<std::string> PatchPauseMenu(std::string_view xml, bool gyro_rows) {
  constexpr std::string_view kLanguagePref = "<MenuPref>PREF_CURRENT_LANGUAGE</MenuPref>";
  constexpr std::string_view kFinal = " <Contexts>*NONE*,Final</Contexts>";
  constexpr std::string_view kFacebookPane = "<cTextId>PM_PANE_FB</cTextId>";
  constexpr std::string_view kFacebookScreenId = "MENU_UNIQUE_ID_SETTINGS_FACEBOOK";
  constexpr std::string_view kGraphicsScreenId = "MENU_UNIQUE_ID_SETTINGS_SIXAXIS";
  constexpr std::string_view kGraphicsScreen = "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuScreen>";
  constexpr std::string_view kResolutionList = "<MenuOption>MENU_OPTION_DISPLAY_GPS_SPEECH</MenuOption>";
  constexpr std::string_view kControlsScreen = "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_CONTROLS</MenuScreen>";
  constexpr std::string_view kControlsRestore = "<MenuUniqueIdHash>RESTORE_DEFAULTS_CONTROLS</MenuUniqueIdHash>";

  std::string text(xml);
  const size_t language = FindOnce(text, kLanguagePref);
  if (language == std::string::npos) return {};
  const size_t line_end = text.find('\n', language);
  const size_t final_at = text.find(kFinal, language);
  if (final_at == std::string::npos || final_at > line_end) return {};
  text.erase(final_at, kFinal.size());

  const size_t pane = FindOnce(text, kFacebookPane);
  if (pane == std::string::npos) return {};
  const size_t pane_end = text.find("</Item>", pane);
  const size_t link = text.find(kFacebookScreenId, pane);
  if (pane_end == std::string::npos || link == std::string::npos || link > pane_end) return {};
  text.replace(link, kFacebookScreenId.size(), kGraphicsScreenId);
  text.replace(pane, kFacebookPane.size(), "<cTextId>GTAVNX_PANE_GFX</cTextId>");

  const size_t list = FindOnce(text, kResolutionList);
  if (list == std::string::npos ||
      !ReplaceBetween(text, list, "<MenuDisplayOptions>", "</MenuDisplayOptions>", ResolutionValues()))
    return {};

  const size_t screen = FindOnce(text, kGraphicsScreen);
  if (screen == std::string::npos || !ReplaceBetween(text, screen, "<MenuItems>", "</MenuItems>", GraphicsItems()))
    return {};

  if (gyro_rows) {
    const size_t controls = FindOnce(text, kControlsScreen);
    if (controls == std::string::npos) return {};
    const size_t items_end = text.find("</MenuItems>", controls);
    const size_t restore = text.find(kControlsRestore, controls);
    if (items_end == std::string::npos || restore == std::string::npos || restore > items_end) return {};
    text.insert(text.rfind("<Item>", restore), ControlItems());
  }
  if (!RemoveOnlineTabs(text)) return {};
  return text;
}

int ToPref(int row, const Cvars& c) {
  switch (row) {
    case 0: return NearestStep(kResolutionSteps, c.render_scale, [](int i) { return kResolutionScales[size_t(i)]; });
    case 1: return c.msaa;
    case 2: return c.fsr_sharpness >= 0.0;
    case 3: return NearestStep(kSliderTop + 1, c.density, PopulationDensity);
    case 4: return c.lod_scale <= 0.0 ? kSliderTop : NearestStep(kSliderTop, c.lod_scale, SliderScale);
    case 5: return c.shadow_scale <= 0.0 ? kSliderTop : NearestStep(kSliderTop + 1, c.shadow_scale, SliderScale);
    case 6: return c.light_shadows;
    case 7: return c.reflections;
    case 8: return c.grass;
    case 9: return c.procobj;
    case 10: return c.distant_cars;
    case 11: return c.gyro_mode > 0;
    default: return NearestStep(kSliderTop + 1, c.gyro_sensitivity, GyroSensitivity);
  }
}

void FromPref(int row, int value, Cvars& c) {
  switch (row) {
    case 0: c.render_scale = kResolutionScales[size_t(std::clamp(value, 0, kResolutionSteps - 1))]; break;
    case 1: c.msaa = value != 0; break;
    case 2: c.fsr_sharpness = value ? 0.25 : -1.0; break;
    case 3: {
      const int v = std::clamp(value, 0, kSliderTop);
      c.density = PopulationDensity(v);
      c.pop_budget = v <= 3 ? 1 : 3;
      c.pop_range = v <= 3 ? 0.8 : 1.0;
      c.ambient_traffic = v > 3;
      break;
    }
    case 4: c.lod_scale = value >= kSliderTop ? 0.0 : SliderScale(std::clamp(value, 0, kSliderTop)); break;
    case 5: c.shadow_scale = SliderScale(std::clamp(value, 0, kSliderTop)); break;
    case 6: c.light_shadows = value != 0; break;
    case 7: c.reflections = value != 0; break;
    case 8: c.grass = value != 0; break;
    case 9: c.procobj = value != 0; break;
    case 10: c.distant_cars = value != 0; break;
    case 11: c.gyro_mode = value ? std::max(c.gyro_mode, 1) : 0; break;
    default: c.gyro_sensitivity = GyroSensitivity(std::clamp(value, 0, kSliderTop)); break;
  }
}

int ChangedRow(const RowValues& shown, const RowValues& now) {
  int changed = -1;
  for (size_t row = 0; row < shown.size(); ++row) {
    if (shown[row] == now[row]) continue;
    if (changed >= 0) return -1;
    changed = int(row);
  }
  return changed;
}

std::optional<uint32_t> ProfileLanguage(std::span<const uint8_t> profile) {
  constexpr uint32_t kLanguageSetting = 206;
  constexpr std::array<uint32_t, 12> kXLanguages = {1, 4, 3, 6, 5, 9, 11, 12, 7, 8, 0, 5};
  const auto word = [&](size_t at) {
    return uint32_t(profile[at]) << 24 | uint32_t(profile[at + 1]) << 16 | uint32_t(profile[at + 2]) << 8 |
           uint32_t(profile[at + 3]);
  };
  for (size_t at = 0; at + 8 <= profile.size(); at += 8) {
    if (word(at) != kLanguageSetting) continue;
    const uint32_t language = word(at + 4);
    if (language >= kXLanguages.size() || !kXLanguages[language]) return std::nullopt;
    return kXLanguages[language];
  }
  return std::nullopt;
}

}  // namespace gtav::menu
