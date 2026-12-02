#include "menu/menu_xml.h"
#include "menu/read_patches.h"
#include "menu/rpf.h"

#include <rex/system_language.h>

#include "crypto/rijndael-alg-fst.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <vector>

#define CHECK(condition)                                                          \
  do {                                                                            \
    if (!(condition)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
      std::abort();                                                               \
    }                                                                             \
  } while (0)

namespace {

void PutBe32(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v >> 24));
  out.push_back(uint8_t(v >> 16));
  out.push_back(uint8_t(v >> 8));
  out.push_back(uint8_t(v));
}

void PutBe64(std::vector<uint8_t>& out, uint64_t v) {
  PutBe32(out, uint32_t(v >> 32));
  PutBe32(out, uint32_t(v));
}

std::array<uint8_t, 32> Key(uint8_t first) {
  std::array<uint8_t, 32> key{};
  for (size_t i = 0; i < key.size(); ++i) key[i] = uint8_t(first + i);
  return key;
}

std::filesystem::path WritePlainRpf(const std::string& text) {
  std::vector<uint8_t> toc;
  PutBe32(toc, 0x7FFFFF00);
  PutBe32(toc, 0);
  PutBe32(toc, 1);
  PutBe32(toc, 1);
  const uint64_t blocks = 1;
  PutBe64(toc, (blocks << 40) | 1);
  PutBe32(toc, uint32_t(text.size()));
  PutBe32(toc, 0);
  const char names[] = "\0x.xml\0\0\0\0\0\0\0\0\0";
  toc.insert(toc.end(), names, names + 16);
  const auto key = Key(0x00);
  uint32_t rk[60];
  const int rounds = rijndaelKeySetupEnc(rk, key.data(), 256);
  for (size_t i = 0; i < toc.size(); i += 16) rijndaelEncrypt(rk, rounds, &toc[i], &toc[i]);
  std::vector<uint8_t> file;
  file.insert(file.end(), {'R', 'P', 'F', '7'});
  PutBe32(file, 2);
  PutBe32(file, 16);
  PutBe32(file, 0x0FFFFFF7);
  file.insert(file.end(), toc.begin(), toc.end());
  file.resize(512 * blocks, 0);
  file.insert(file.end(), text.begin(), text.end());
  const auto path = std::filesystem::temp_directory_path() / "gtav_menu_test.rpf";
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
  return path;
}

void test_strip_xmem_chunks() {
  const std::vector<uint8_t> chunks = {0xFF, 0x00, 0x10, 0x00, 0x03, 'a', 'b', 'c', 0x00, 0x02, 'd', 'e'};
  const std::vector<uint8_t> raw = gtav::menu::StripXMemChunks(chunks);
  CHECK(std::string(raw.begin(), raw.end()) == "abcde");
}

void test_read_rpf_plain() {
  const std::string text = "<?xml version=\"1.0\"?><CMenuArray/>";
  const auto path = WritePlainRpf(text);
  const auto key = Key(0x00);
  const auto found = gtav::menu::ReadRpfFile(path, "x.xml", key);
  CHECK(found && *found == text);
  CHECK(!gtav::menu::ReadRpfFile(path, "y.xml", key));
  CHECK(!gtav::menu::ReadRpfFile(path, "x.xml", Key(0xFF)));
  std::filesystem::remove(path);
}

const char kMenu[] =
    "<CMenuArray>\n"
    "<DisplayValues>\n"
    "<Item>\n<MenuOption>MENU_OPTION_DISPLAY_GPS_SPEECH</MenuOption>\n"
    "<MenuDisplayOptions>\n<Item> <cTextId>OLD_VALUE</cTextId> </Item>\n</MenuDisplayOptions>\n</Item>\n"
    "</DisplayValues>\n"
    "<Item> <cTextId>PM_PANE_FB</cTextId> <MenuAction>MENU_OPTION_ACTION_LINK</MenuAction> "
    "<MenuUniqueId>MENU_UNIQUE_ID_SETTINGS_FACEBOOK</MenuUniqueId> </Item>\n"
    "<Item> <cTextId>MO_SIXAXIS</cTextId> <MenuAction>MENU_OPTION_ACTION_LINK</MenuAction> "
    "<MenuUniqueId>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuUniqueId> <Contexts>*ALL*,PS3</Contexts></Item>\n"
    "<Item> <cTextId>MO_LAN</cTextId> <MenuPref>PREF_CURRENT_LANGUAGE</MenuPref>\t<MenuUniqueId>X</MenuUniqueId> "
    "<Contexts>*NONE*,Final</Contexts></Item>\n"
    "<Item>\n<MenuScreen>MENU_UNIQUE_ID_SETTINGS_FACEBOOK</MenuScreen>\n<depth>2</depth>\n"
    "<MenuItems>\n<Item> <cTextId>OLD_ROW</cTextId> </Item>\n</MenuItems>\n</Item>\n"    "<Item>\n<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuScreen>\n<depth>2</depth>\n"
    "<MenuItems>\n<Item> <cTextId>OLD_MOTION</cTextId> </Item>\n</MenuItems>\n</Item>\n"
    "</CMenuArray>\n";

size_t Count(const std::string& text, const std::string& what) {
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
  return n;
}

void test_patch_pause_menu() {
  const auto patched = gtav::menu::PatchPauseMenu(kMenu);
  CHECK(patched);
  CHECK(Count(*patched, "*NONE*,Final") == 0);
  CHECK(Count(*patched, "<MenuPref>PREF_CURRENT_LANGUAGE</MenuPref>") == 1);
  CHECK(Count(*patched, "PM_PANE_FB") == 0);
  CHECK(Count(*patched, "<cTextId>GTAVNX_PANE_GFX</cTextId>") == 1);
  CHECK(Count(*patched, "OLD_ROW") == 1);
  CHECK(Count(*patched, "OLD_MOTION") == 0);
  CHECK(Count(*patched, "<cTextId>GTAVNX_PANE_GFX</cTextId> <MenuAction>MENU_OPTION_ACTION_LINK</MenuAction> "
                        "<MenuUniqueId>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuUniqueId>") == 1);
  CHECK(Count(*patched, "<MenuPref>") == 12);
  CHECK(Count(*patched, "<MenuPref>PREF_MP_CAMERA_ZOOM_ON_FOOT</MenuPref>") == 1);
  CHECK(Count(*patched, "<MenuPref>PREF_FACEBOOK_UPDATES</MenuPref>") == 1);
  CHECK(Count(*patched, "<MenuUniqueIdHash>RESTORE_DEFAULTS_GTAVNX_GRAPHICS</MenuUniqueIdHash>") == 1);
  CHECK(Count(*patched, "OLD_VALUE") == 0);
  CHECK(Count(*patched, "<cTextId>GTAVNX_RES_0</cTextId>") == 1);
  CHECK(Count(*patched, "<cTextId>GTAVNX_RES_4</cTextId>") == 1);
  CHECK(Count(*patched, "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuScreen>") == 1);
  CHECK(Count(*patched, "MENU_UNIQUE_ID_SETTINGS_FACEBOOK") == 1);
}

void test_patch_pause_menu_needs_each_anchor_once() {
  const std::string menu = kMenu;
  std::string twice = menu;
  twice.insert(twice.find("</CMenuArray>"), "<Item> <cTextId>PM_PANE_FB</cTextId> </Item>\n");
  CHECK(!gtav::menu::PatchPauseMenu(twice));
  std::string no_screen = menu;
  no_screen.replace(no_screen.find("<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS"), 43, "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_OTHER__");
  CHECK(!gtav::menu::PatchPauseMenu(no_screen));
  std::string no_final = menu;
  no_final.replace(no_final.find("*NONE*,Final"), 12, "*NONE*,Other");
  CHECK(!gtav::menu::PatchPauseMenu(no_final));
}

void test_rows_round_trip() {
  const int ranges[gtav::menu::kGraphicsRows.size()] = {5, 2, 2, 11, 11, 11, 2, 2, 2, 2, 2};
  for (int row = 0; row < int(gtav::menu::kGraphicsRows.size()); ++row)
    for (int value = 0; value < ranges[row]; ++value) {
      gtav::menu::Cvars cvars{};
      gtav::menu::FromPref(row, value, cvars);
      CHECK(gtav::menu::ToPref(row, cvars) == value);
    }
}

void test_rows_nearest_step() {
  gtav::menu::Cvars cvars{};
  cvars.render_scale = 0.55;
  const int resolution = gtav::menu::ToPref(0, cvars);
  CHECK(resolution == 0 || resolution == 1);
  cvars.render_scale = 2.0;
  CHECK(gtav::menu::ToPref(0, cvars) == 4);
  cvars.density = 0.3;
  CHECK(gtav::menu::ToPref(3, cvars) == 3);
  cvars.lod_scale = 0.0;
  CHECK(gtav::menu::ToPref(4, cvars) == 10);
  cvars.shadow_scale = 0.5;
  CHECK(gtav::menu::ToPref(5, cvars) == 0);
  cvars.shadow_scale = 0.0;
  CHECK(gtav::menu::ToPref(5, cvars) == 10);
  cvars.fsr_sharpness = -1.0;
  CHECK(gtav::menu::ToPref(2, cvars) == 0);
}

void test_population_steps() {
  gtav::menu::Cvars cvars{};
  gtav::menu::FromPref(3, 3, cvars);
  CHECK(cvars.density > 0.29 && cvars.density < 0.31 && cvars.pop_budget == 1 && cvars.pop_range < 0.81 &&
        !cvars.ambient_traffic);
  gtav::menu::FromPref(3, 10, cvars);
  CHECK(cvars.density > 0.99 && cvars.pop_budget == 3 && cvars.pop_range > 0.99 && cvars.ambient_traffic);
  gtav::menu::FromPref(3, 0, cvars);
  CHECK(cvars.density > 0.04 && cvars.density < 0.06);
}

void test_changed_row() {
  std::array<int, gtav::menu::kGraphicsRows.size()> shown{0, 0, 0, 3, 10, 0, 0, 0, 0, 0, 0};
  auto now = shown;
  CHECK(gtav::menu::ChangedRow(shown, now) == -1);
  now[3] = 4;
  CHECK(gtav::menu::ChangedRow(shown, now) == 3);
  for (int pref_index : {41, 42, 43, 44, 45, 46, 32})
    for (size_t row = 0; row < now.size(); ++row)
      if (gtav::menu::kGraphicsRows[row].pref_index == pref_index) now[row] = 1;
  CHECK(gtav::menu::ChangedRow(shown, now) == -1);
}

void test_pause_menu_archive() {
  const auto root = std::filesystem::temp_directory_path() / "gtav_menu_archive_test";
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root / "game");
  std::filesystem::create_directories(root / "update");
  CHECK(gtav::menu::PauseMenuArchive(root / "game", root / "update") == root / "game" / "common.rpf");
  std::ofstream(root / "update" / "update.rpf", std::ios::binary) << "broken";
  CHECK(gtav::menu::PauseMenuArchive(root / "game", root / "update") == root / "update" / "update.rpf");
  std::filesystem::remove_all(root);
}

std::vector<uint8_t> Bytes(std::string_view text) { return std::vector<uint8_t>(text.begin(), text.end()); }

void test_apply_patches() {
  const std::vector<gtav::menu::ReadPatch> patches = {
      {95, Bytes("abcdefgh")}, {108, Bytes("12345")}, {103, Bytes("Q")}, {200, Bytes("zz")}};
  std::vector<uint8_t> data(10, 'x');
  gtav::menu::ApplyPatches(patches, 100, data);
  CHECK(std::string(data.begin(), data.end()) == "fghQxxxx12");
}

void test_extend_read() {
  const std::vector<gtav::menu::ReadPatch> patches = {{1024, Bytes("DATA")}, {10, Bytes("in")}};
  std::vector<uint8_t> buffer(8, '?');
  CHECK(gtav::menu::ExtendRead(patches, 1024, buffer, 0) == 4);
  CHECK(std::string(buffer.begin(), buffer.begin() + 4) == "DATA");
  std::vector<uint8_t> straddle(40, '?');
  CHECK(gtav::menu::ExtendRead(patches, 990, straddle, 10) == 38);
  CHECK(std::all_of(straddle.begin() + 10, straddle.begin() + 34, [](uint8_t b) { return b == 0; }));
  CHECK(std::string(straddle.begin() + 34, straddle.begin() + 38) == "DATA");
  CHECK(straddle[0] == '?' && straddle[38] == '?');
  std::vector<uint8_t> full(10, '?');
  CHECK(gtav::menu::ExtendRead(patches, 0, full, 10) == 0);
  std::vector<uint8_t> miss(8, '?');
  CHECK(gtav::menu::ExtendRead(patches, 2000, miss, 0) == 0);
}

void test_patched_size() {
  const std::vector<gtav::menu::ReadPatch> patches = {{10, Bytes("12345")}, {1024, Bytes("DATA")}};
  CHECK(gtav::menu::PatchedSize(patches, 1000) == 1028);
  CHECK(gtav::menu::PatchedSize(patches, 5000) == 5000);
}

void test_language_codes() {
  CHECK(rex::XLanguageFromCode("ru") == 12);
  CHECK(rex::XLanguageFromCode("ru-RU") == 12);
  CHECK(rex::XLanguageFromCode("zh-Hant") == 8);
  CHECK(rex::XLanguageFromCode("zh-TW") == 8);
  CHECK(rex::XLanguageFromCode("zh-Hans") == 10);
  CHECK(rex::XLanguageFromCode("pt-BR") == 9);
  CHECK(rex::XLanguageFromCode("en-GB") == 1);
  CHECK(rex::XLanguageFromCode("ja") == 2);
  CHECK(rex::XLanguageFromCode("pl") == 11);
  CHECK(rex::XLanguageFromCode("nl") == 1);
  CHECK(rex::XLanguageFromCode("") == 1);
}

}  // namespace

int main() {
  test_strip_xmem_chunks();
  test_read_rpf_plain();
  test_patch_pause_menu();
  test_patch_pause_menu_needs_each_anchor_once();
  test_rows_round_trip();
  test_rows_nearest_step();
  test_population_steps();
  test_changed_row();
  test_pause_menu_archive();
  test_apply_patches();
  test_extend_read();
  test_patched_size();
  test_language_codes();
  std::puts("ok");
  return 0;
}
