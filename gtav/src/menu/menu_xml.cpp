#include "menu_xml.h"

#include <fmt/format.h>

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

std::string GraphicsItems() {
  std::string items = "\n";
  for (const GraphicsRow& row : kGraphicsRows)
    items += fmt::format(
        "\t\t\t\t<Item> <cTextId>{}</cTextId> <MenuAction>MENU_OPTION_ACTION_PREF_CHANGE</MenuAction> "
        "<MenuPref>{}</MenuPref> <MenuOption>{}</MenuOption> <MenuUniqueId>MENU_UNIQUE_ID_SETTINGS_LIST</MenuUniqueId> "
        "</Item>\n",
        row.label, row.pref, row.option);
  items += "\t\t\t\t<Item> <cTextId>MO_RDF</cTextId> <MenuAction>MENU_OPTION_ACTION_TRIGGER</MenuAction> "
           "<MenuUniqueIdHash>RESTORE_DEFAULTS_GTAVNX_GRAPHICS</MenuUniqueIdHash> </Item>\n\t\t\t";
  return items;
}

std::string ResolutionValues() {
  std::string values = "\n";
  for (int i = 0; i < kResolutionSteps; ++i)
    values += fmt::format("\t\t\t\t<Item> <cTextId>GTAVNX_RES_{}</cTextId> </Item>\n", i);
  return values + "\t\t\t";
}

}  // namespace

std::optional<std::string> PatchPauseMenu(std::string_view xml) {
  constexpr std::string_view kLanguagePref = "<MenuPref>PREF_CURRENT_LANGUAGE</MenuPref>";
  constexpr std::string_view kFinal = " <Contexts>*NONE*,Final</Contexts>";
  constexpr std::string_view kFacebookPane = "<cTextId>PM_PANE_FB</cTextId>";
  constexpr std::string_view kFacebookScreenId = "MENU_UNIQUE_ID_SETTINGS_FACEBOOK";
  constexpr std::string_view kGraphicsScreenId = "MENU_UNIQUE_ID_SETTINGS_SIXAXIS";
  constexpr std::string_view kGraphicsScreen = "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuScreen>";
  constexpr std::string_view kResolutionList = "<MenuOption>MENU_OPTION_DISPLAY_GPS_SPEECH</MenuOption>";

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
  return text;
}

}  // namespace gtav::menu
