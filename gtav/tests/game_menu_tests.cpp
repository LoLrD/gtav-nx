#include "menu/menu_xml.h"
#include "menu/rpf.h"

#include "crypto/rijndael-alg-fst.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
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

}  // namespace

int main() {
  test_strip_xmem_chunks();
  test_read_rpf_plain();
  test_patch_pause_menu();
  test_patch_pause_menu_needs_each_anchor_once();
  std::puts("ok");
  return 0;
}
