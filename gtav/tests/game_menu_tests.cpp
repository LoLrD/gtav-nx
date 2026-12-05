#include "menu/gfx_movie.h"
#include "menu/menu_xml.h"
#include "menu/read_patches.h"
#include "menu/rpf.h"
#include "native/frame.h"
#include "native/memory_guard.h"
#include "native/textures.h"
#include "native/xenos_regs.h"
#include "shader_harvest.h"

#include <rex/audio/conversion.h>
#include <rex/audio/xma/context.h>
#include <rex/audio/xma/frame_cache.h>
#include <rex/chrono/clock.h>
#include <rex/cvar.h>
#include <rex/filesystem/devices/host_path_device.h>
#include <rex/filesystem/devices/host_path_file.h>
#include <rex/filesystem/entry.h>
#include <rex/filesystem/file.h>
#include <rex/graphics/pipeline/texture/util.h>
#include <rex/ppc/context.h>
#include <rex/system_language.h>
#include <rex/system/xam/content_manager.h>
#include <rex/system_user.h>
#include <rex/thread/timer_queue.h>

#include "crypto/rijndael-alg-fst.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <limits>
#include <new>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#define CHECK(condition)                                                          \
  do {                                                                            \
    if (!(condition)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
      std::abort();                                                               \
    }                                                                             \
  } while (0)

namespace {
thread_local long t_new_budget = -1;
thread_local size_t t_new_refuse_from = ~size_t(0);
thread_local size_t t_new_largest = 0;
thread_local size_t t_new_calls = 0;
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  ++t_new_calls;
  if (size > t_new_largest) t_new_largest = size;
  if (t_new_budget == 0 || size >= t_new_refuse_from) return nullptr;
  if (t_new_budget > 0) --t_new_budget;
  return std::malloc(size ? size : 1);
}
void* operator new(std::size_t size) {
  void* p = operator new(size, std::nothrow);
  if (!p) throw std::bad_alloc();
  return p;
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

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

struct TestEntry {
  std::string name;
  uint32_t first = 0, count = 0;
  std::vector<uint8_t> data;
  bool dir = false;
};

std::vector<uint8_t> BuildRpf(const std::vector<TestEntry>& entries, const std::array<uint8_t, 32>& key) {
  std::string names;
  std::vector<uint32_t> name_at;
  for (const TestEntry& e : entries) {
    name_at.push_back(uint32_t(names.size()));
    names += e.name;
    names += '\0';
  }
  names.resize((names.size() + 15) & ~size_t(15), '\0');
  const size_t toc_size = entries.size() * 16 + names.size();
  uint64_t block = (16 + toc_size + 511) / 512;
  std::vector<uint8_t> toc;
  std::vector<std::pair<uint64_t, const std::vector<uint8_t>*>> data;
  for (size_t i = 0; i < entries.size(); ++i) {
    const TestEntry& e = entries[i];
    if (e.dir) {
      PutBe32(toc, 0x7FFFFF00);
      PutBe32(toc, name_at[i]);
      PutBe32(toc, e.first);
      PutBe32(toc, e.count);
      continue;
    }
    PutBe64(toc, (block << 40) | name_at[i]);
    PutBe32(toc, uint32_t(e.data.size()));
    PutBe32(toc, 0);
    data.emplace_back(block, &e.data);
    block += (e.data.size() + 511) / 512;
  }
  toc.insert(toc.end(), names.begin(), names.end());
  uint32_t rk[60];
  const int rounds = rijndaelKeySetupEnc(rk, key.data(), 256);
  for (size_t i = 0; i < toc.size(); i += 16) rijndaelEncrypt(rk, rounds, &toc[i], &toc[i]);
  std::vector<uint8_t> file = {'R', 'P', 'F', '7'};
  PutBe32(file, uint32_t(entries.size()));
  PutBe32(file, uint32_t(names.size()));
  PutBe32(file, 0x0FFFFFF7);
  file.insert(file.end(), toc.begin(), toc.end());
  for (const auto& [at, bytes] : data) {
    file.resize(at * 512, 0);
    file.insert(file.end(), bytes->begin(), bytes->end());
  }
  return file;
}

std::vector<uint8_t> NestedRpf(const std::array<uint8_t, 32>& key) {
  const std::vector<uint8_t> inner = BuildRpf(
      {{"", 1, 2, {}, true}, {"a.bin", 0, 0, {'A', 'A'}}, {"f.bin", 0, 0, {'O', 'L', 'D'}}}, key);
  return BuildRpf({{"", 1, 2, {}, true}, {"data", 3, 1, {}, true}, {"top.bin", 0, 0, {'T'}}, {"inner.rpf", 0, 0, inner}},
                  key);
}

gtav::menu::RpfReader Reader(const std::vector<uint8_t>& file) {
  return [&file](uint64_t offset, std::span<uint8_t> out) {
    if (offset + out.size() > file.size()) return false;
    std::memcpy(out.data(), file.data() + offset, out.size());
    return true;
  };
}

std::string Text(const std::optional<std::vector<uint8_t>>& bytes) {
  return bytes ? std::string(bytes->begin(), bytes->end()) : std::string("<none>");
}

void test_find_nested_entry() {
  const auto key = Key(0x10);
  const std::vector<uint8_t> file = NestedRpf(key);
  const auto read = Reader(file);
  const auto top = gtav::menu::FindRpfEntry(read, 0, "top.bin", key);
  CHECK(top && Text(gtav::menu::ReadRpfEntry(read, *top, key)) == "T");
  const auto nested = gtav::menu::FindRpfEntry(read, 0, "data/inner.rpf/f.bin", key);
  CHECK(nested && Text(gtav::menu::ReadRpfEntry(read, *nested, key)) == "OLD");
  CHECK(!gtav::menu::FindRpfEntry(read, 0, "data/inner.rpf/missing.bin", key));
  CHECK(!gtav::menu::FindRpfEntry(read, 0, "inner.rpf/f.bin", key));
  CHECK(!gtav::menu::FindRpfEntry(read, 0, "data/inner.rpf/f.bin", Key(0x77)));
}

void test_for_each_rpf_file() {
  const auto key = Key(0x10);
  const std::vector<uint8_t> file = NestedRpf(key);
  std::vector<std::string> seen;
  gtav::menu::ForEachRpfFile(Reader(file), 0, key,
                             [&](const std::string& path, const gtav::menu::RpfEntry&) { seen.push_back(path); });
  std::sort(seen.begin(), seen.end());
  CHECK((seen == std::vector<std::string>{"data/inner.rpf", "data/inner.rpf/a.bin", "data/inner.rpf/f.bin",
                                          "top.bin"}));
  std::vector<std::string> none;
  gtav::menu::ForEachRpfFile(Reader(file), 0, Key(0x77),
                             [&](const std::string& path, const gtav::menu::RpfEntry&) { none.push_back(path); });
  CHECK(none.empty());
}

void test_find_shader_containers() {
  std::vector<uint8_t> data = {1, 2, 3};
  auto container = [&](uint8_t kind, uint32_t a, uint32_t b) {
    const size_t at = data.size();
    PutBe32(data, 0x102A1100u | kind);
    PutBe32(data, a);
    PutBe32(data, b);
    data.resize(at + a + b, 0xAB);
    return at;
  };
  const size_t ps = container(0, 0x30, 0x10);
  data.insert(data.end(), {0x10, 0x2A, 0x11, 0x00, 0, 0, 0, 0});
  const size_t vs = container(1, 0x20, 0x40);
  PutBe32(data, 0x102A1100u);
  PutBe32(data, 0x7FFFFFF0u);
  PutBe32(data, 0x10u);
  const auto found = gtav::shader_harvest::FindShaderContainers(data);
  CHECK(found.size() == 2);
  CHECK(found[0].pixel && found[0].bytes.data() == data.data() + ps && found[0].bytes.size() == 0x40);
  CHECK(!found[1].pixel && found[1].bytes.data() == data.data() + vs && found[1].bytes.size() == 0x60);
}

void test_relocate_entry() {
  const auto key = Key(0x10);
  const std::vector<uint8_t> file = NestedRpf(key);
  const auto read = Reader(file);
  const auto archive = gtav::menu::FindRpfEntry(read, 0, "data/inner.rpf", key);
  const auto entry = gtav::menu::FindRpfEntry(read, 0, "data/inner.rpf/f.bin", key);
  CHECK(archive && entry);
  const std::vector<uint8_t> fresh(1300, 'N');
  const auto patches = gtav::menu::RelocateRpfEntry(*archive, *entry, fresh, file.size(), key);
  CHECK(patches.size() == 3);
  const gtav::menu::RpfReader patched = [&](uint64_t offset, std::span<uint8_t> out) {
    const size_t have = offset < file.size() ? std::min<size_t>(out.size(), size_t(file.size() - offset)) : 0;
    if (have) std::memcpy(out.data(), file.data() + offset, have);
    gtav::menu::ApplyPatches(patches, offset, out.first(have));
    const size_t total = have == out.size() ? have : gtav::menu::ExtendRead(patches, offset, out, have);
    return total == out.size();
  };
  const auto moved = gtav::menu::FindRpfEntry(patched, 0, "data/inner.rpf/f.bin", key);
  CHECK(moved && moved->data_at >= file.size() && moved->data_at % 512 == 0 && !moved->encrypted && moved->packed == 0);
  CHECK(Text(gtav::menu::ReadRpfEntry(patched, *moved, key)) == std::string(1300, 'N'));
  const auto other = gtav::menu::FindRpfEntry(patched, 0, "data/inner.rpf/a.bin", key);
  CHECK(other && Text(gtav::menu::ReadRpfEntry(patched, *other, key)) == "AA");
  CHECK(gtav::menu::PatchedSize(patches, file.size()) == moved->data_at + 1300);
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
    "<Item>\n<MenuScreen>MENU_UNIQUE_ID_SETTINGS_CONTROLS</MenuScreen>\n<depth>2</depth>\n<MenuItems>\n"
    "\t\t\t\t<Item> <cTextId>MO_VIB</cTextId> <MenuPref>PREF_VIBRATION</MenuPref> </Item>\n"
    "\t\t\t\t<Item> <cTextId>MO_RDF</cTextId> <MenuAction>MENU_OPTION_ACTION_TRIGGER</MenuAction> "
    "<MenuUniqueIdHash>RESTORE_DEFAULTS_CONTROLS</MenuUniqueIdHash> </Item>\n</MenuItems>\n</Item>\n"
    "<!-- <Item>\n<MenuScreen>MENU_UNIQUE_ID_SETTINGS_CAMERA</MenuScreen>\n<MenuItems>\n"
    "\t\t\t\t<Item> <cTextId>MO_RDF</cTextId> <MenuAction>MENU_OPTION_ACTION_TRIGGER</MenuAction> "
    "<MenuUniqueIdHash>RESTORE_DEFAULTS_CONTROLS</MenuUniqueIdHash> </Item>\n</MenuItems>\n</Item> -->\n"
    "<Item>\n<MenuScreen>MENU_UNIQUE_ID_HEADER</MenuScreen>\n<MenuItems>\n"
    "\t<Item> <cTextId>PM_SCR_MAP</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_MAP</MenuUniqueId> </Item>\n"
    "\t<Item> <cTextId>PM_SCR_MIS</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_MISSION_CREATOR</MenuUniqueId> </Item>\n"
    "\t<Item> <cTextId>PM_SCR_FRI</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_FRIENDS</MenuUniqueId> </Item>\n"
    "\t<!--<Item> <cTextId>PM_SCR_SOC</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_SOCIALCLUB</MenuUniqueId> </Item>-->\n"
    "\t<Item> <cTextId>PM_SCR_GAL</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_GALLERY</MenuUniqueId> </Item>\n"
    "\t<Item> <cTextId>CMRC_GOTOSTORE</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_STORE</MenuUniqueId> </Item>\n"
    "</MenuItems>\n</Item>\n"
    "<Item>\n<MenuScreen>MENU_UNIQUE_ID_HEADER_MULTIPLAYER</MenuScreen>\n<MenuItems>\n"
    "\t<Item> <cTextId>PM_SCR_MIS</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_MISSION_CREATOR</MenuUniqueId> </Item>\n"
    "\t<Item> <cTextId>PM_SCR_FRI</cTextId> <MenuUniqueId>MENU_UNIQUE_ID_FRIENDS_MP</MenuUniqueId> </Item>\n"
    "</MenuItems>\n</Item>\n"
    "</CMenuArray>\n";

size_t Count(const std::string& text, const std::string& what) {
  size_t n = 0;
  for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + 1)) ++n;
  return n;
}

void test_patch_pause_menu() {
  const auto patched = gtav::menu::PatchPauseMenu(kMenu, false);
  CHECK(patched);
  CHECK(Count(*patched, "*NONE*,Final") == 0);
  CHECK(Count(*patched, "<MenuPref>PREF_CURRENT_LANGUAGE</MenuPref>") == 1);
  CHECK(Count(*patched, "PM_PANE_FB") == 0);
  CHECK(Count(*patched, "<cTextId>GTAVNX_PANE_GFX</cTextId>") == 1);
  CHECK(Count(*patched, "OLD_ROW") == 1);
  CHECK(Count(*patched, "OLD_MOTION") == 0);
  CHECK(Count(*patched, "<cTextId>GTAVNX_PANE_GFX</cTextId> <MenuAction>MENU_OPTION_ACTION_LINK</MenuAction> "
                        "<MenuUniqueId>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuUniqueId>") == 1);
  CHECK(Count(*patched, "<MenuPref>") == 13);
  CHECK(Count(*patched, "GTAVNX_GYRO") == 0);
  CHECK(Count(*patched, "<MenuPref>PREF_MP_CAMERA_ZOOM_ON_FOOT</MenuPref>") == 1);
  CHECK(Count(*patched, "<MenuPref>PREF_FACEBOOK_UPDATES</MenuPref>") == 1);
  CHECK(Count(*patched, "<MenuUniqueIdHash>RESTORE_DEFAULTS_GTAVNX_GRAPHICS</MenuUniqueIdHash>") == 1);
  CHECK(Count(*patched, "OLD_VALUE") == 0);
  CHECK(Count(*patched, "<cTextId>GTAVNX_RES_0</cTextId>") == 1);
  CHECK(Count(*patched, "<cTextId>GTAVNX_RES_4</cTextId>") == 1);
  CHECK(Count(*patched, "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuScreen>") == 1);
  CHECK(Count(*patched, "MENU_UNIQUE_ID_SETTINGS_FACEBOOK") == 1);
}

void test_patch_pause_menu_online_tabs() {
  const auto patched = gtav::menu::PatchPauseMenu(kMenu, false);
  CHECK(patched);
  const std::string header = patched->substr(patched->find("<MenuScreen>MENU_UNIQUE_ID_HEADER</MenuScreen>"),
                                             patched->find("MENU_UNIQUE_ID_HEADER_MULTIPLAYER") -
                                                 patched->find("<MenuScreen>MENU_UNIQUE_ID_HEADER</MenuScreen>"));
  CHECK(Count(header, "<MenuUniqueId>MENU_UNIQUE_ID_MAP</MenuUniqueId>") == 1);
  CHECK(Count(header, "MENU_UNIQUE_ID_GALLERY") == 0);
  CHECK(Count(header, "MENU_UNIQUE_ID_MISSION_CREATOR") == 0);
  CHECK(Count(header, "<MenuUniqueId>MENU_UNIQUE_ID_FRIENDS</MenuUniqueId>") == 0);
  CHECK(Count(header, "MENU_UNIQUE_ID_STORE") == 0);
  CHECK(Count(header, "<!--<Item> <cTextId>PM_SCR_SOC</cTextId>") == 1);
  CHECK(Count(header, "<Item>") == Count(header, "</Item>"));
  CHECK(Count(*patched, "MENU_UNIQUE_ID_MISSION_CREATOR") == 1);
  CHECK(Count(*patched, "MENU_UNIQUE_ID_FRIENDS_MP") == 1);
  std::string no_store = kMenu;
  no_store.replace(no_store.find("MENU_UNIQUE_ID_STORE"), 20, "MENU_UNIQUE_ID_OTHER");
  CHECK(!gtav::menu::PatchPauseMenu(no_store, false));
}

void test_patch_pause_menu_needs_each_anchor_once() {
  const std::string menu = kMenu;
  std::string twice = menu;
  twice.insert(twice.find("</CMenuArray>"), "<Item> <cTextId>PM_PANE_FB</cTextId> </Item>\n");
  CHECK(!gtav::menu::PatchPauseMenu(twice, false));
  std::string no_screen = menu;
  no_screen.replace(no_screen.find("<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS"), 43, "<MenuScreen>MENU_UNIQUE_ID_SETTINGS_OTHER__");
  CHECK(!gtav::menu::PatchPauseMenu(no_screen, false));
  std::string no_final = menu;
  no_final.replace(no_final.find("*NONE*,Final"), 12, "*NONE*,Other");
  CHECK(!gtav::menu::PatchPauseMenu(no_final, false));
}

void test_patch_pause_menu_gyro_rows() {
  const auto patched = gtav::menu::PatchPauseMenu(kMenu, true);
  CHECK(patched);
  CHECK(Count(*patched, "<MenuPref>") == 15);
  CHECK(Count(*patched, "<cTextId>GTAVNX_GYRO</cTextId>") == 1);
  CHECK(Count(*patched, "<MenuPref>PREF_SIXAXIS_CALIBRATION</MenuPref>") == 1);
  CHECK(Count(*patched, "<MenuPref>PREF_SIXAXIS_ACTIVITY</MenuPref>") == 1);
  const size_t controls = patched->find("MENU_UNIQUE_ID_SETTINGS_CONTROLS");
  const size_t vibration = patched->find("MO_VIB");
  const size_t gyro = patched->find("<cTextId>GTAVNX_GYRO</cTextId>");
  const size_t sensitivity = patched->find("<cTextId>GTAVNX_GYRO_SENS</cTextId>");
  const size_t restore = patched->find("RESTORE_DEFAULTS_CONTROLS");
  CHECK(controls < vibration && vibration < gyro && gyro < sensitivity && sensitivity < restore);
  CHECK(patched->find("\t\t\t\t<Item> <cTextId>GTAVNX_GYRO</cTextId>") != std::string::npos);
  CHECK(patched->find("</Item>\n\t\t\t\t<Item> <cTextId>MO_RDF</cTextId>") != std::string::npos);
  const size_t graphics = patched->find("<MenuScreen>MENU_UNIQUE_ID_SETTINGS_SIXAXIS</MenuScreen>");
  CHECK(patched->find("GTAVNX_GYRO", graphics) > patched->find("</MenuItems>", graphics));
  CHECK(Count(*patched, "GTAVNX_GYRO") == 2);
  CHECK(patched->find("GTAVNX_GYRO") < patched->find("MENU_UNIQUE_ID_SETTINGS_CAMERA"));
  std::string no_restore = kMenu;
  no_restore.replace(no_restore.find("RESTORE_DEFAULTS_CONTROLS"), 25, "RESTORE_DEFAULTS_OTHER___");
  CHECK(gtav::menu::PatchPauseMenu(no_restore, false));
  CHECK(!gtav::menu::PatchPauseMenu(no_restore, true));
}

void test_gyro_rows() {
  gtav::menu::Cvars cvars{};
  cvars.gyro_mode = 2;
  CHECK(gtav::menu::ToPref(11, cvars) == 1);
  gtav::menu::FromPref(11, 1, cvars);
  CHECK(cvars.gyro_mode == 2);
  gtav::menu::FromPref(11, 0, cvars);
  CHECK(cvars.gyro_mode == 0);
  CHECK(gtav::menu::ToPref(11, cvars) == 0);
  gtav::menu::FromPref(11, 1, cvars);
  CHECK(cvars.gyro_mode == 1);
  gtav::menu::FromPref(12, 5, cvars);
  CHECK(cvars.gyro_sensitivity > 0.99 && cvars.gyro_sensitivity < 1.01);
  gtav::menu::FromPref(12, 0, cvars);
  CHECK(cvars.gyro_sensitivity > 0.24 && cvars.gyro_sensitivity < 0.26);
  gtav::menu::FromPref(12, 10, cvars);
  CHECK(cvars.gyro_sensitivity > 3.99 && cvars.gyro_sensitivity < 4.01);
  cvars.gyro_sensitivity = 1.1;
  CHECK(gtav::menu::ToPref(12, cvars) == 5);
  CHECK(gtav::menu::kMenuRows[11].pref_index == 53 && gtav::menu::kMenuRows[12].pref_index == 54);
}

void test_rows_round_trip() {
  const int ranges[gtav::menu::kMenuRows.size()] = {5, 2, 2, 11, 11, 11, 2, 2, 2, 2, 2, 2, 11};
  for (int row = 0; row < int(gtav::menu::kMenuRows.size()); ++row)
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
  std::array<int, gtav::menu::kMenuRows.size()> shown{0, 0, 0, 3, 10, 0, 0, 0, 0, 0, 0};
  auto now = shown;
  CHECK(gtav::menu::ChangedRow(shown, now) == -1);
  now[3] = 4;
  CHECK(gtav::menu::ChangedRow(shown, now) == 3);
  for (int pref_index : {41, 42, 43, 44, 45, 46, 32})
    for (size_t row = 0; row < now.size(); ++row)
      if (gtav::menu::kMenuRows[row].pref_index == pref_index) now[row] = 1;
  CHECK(gtav::menu::ChangedRow(shown, now) == -1);
}

void test_look_presets() {
  const gtav::menu::Look& speed = gtav::menu::kSpeedLook;
  CHECK(std::lround(1280 * speed.render_scale) == 854 && std::lround(720 * speed.render_scale) == 480);
  CHECK(speed.density == 0.5 && speed.pop_budget == 1 && !speed.ambient_traffic && !speed.reverb);
  const gtav::menu::Look& graphics = gtav::menu::kGraphicsLook;
  CHECK(graphics.render_scale == 1.0 && graphics.density == 1.0 && graphics.pop_range == 1.0);
  CHECK(graphics.pop_budget == 3 && graphics.ambient_traffic && graphics.reverb);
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

struct BitWriter {
  std::vector<uint8_t> out;
  int used = 8;

  void Put(uint32_t value, int bits) {
    for (int i = bits - 1; i >= 0; --i) {
      if (used == 8) out.push_back(0), used = 0;
      out.back() |= uint8_t(((value >> i) & 1) << (7 - used));
      ++used;
    }
  }
  void Align() { used = 8; }
};

struct BitReader {
  std::span<const uint8_t> data;
  size_t bit = 0;

  uint32_t Get(int bits) {
    uint32_t value = 0;
    for (int i = 0; i < bits; ++i, ++bit) value = value << 1 | ((data[bit >> 3] >> (7 - (bit & 7))) & 1);
    return value;
  }
  int32_t Signed(int bits) {
    const uint32_t value = Get(bits);
    return bits && (value >> (bits - 1)) ? int32_t(value) - (int32_t(1) << bits) : int32_t(value);
  }
  void Align() { bit = (bit + 7) & ~size_t(7); }
  size_t Byte() const { return bit >> 3; }
};

struct SwfTag {
  uint16_t code;
  std::vector<uint8_t> data;
};

void PutLe16(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v));
  out.push_back(uint8_t(v >> 8));
}

std::vector<uint8_t> RectBytes(int x0, int x1, int y0, int y1) {
  BitWriter w;
  w.Put(13, 5);
  for (int v : {x0, x1, y0, y1}) w.Put(uint32_t(v) & 0x1FFF, 13);
  return w.out;
}

SwfTag ShapeTag(uint16_t id, int x0, int x1, int y0, int y1) {
  std::vector<uint8_t> data;
  PutLe16(data, id);
  const auto rect = RectBytes(x0, x1, y0, y1);
  data.insert(data.end(), rect.begin(), rect.end());
  data.insert(data.end(), {0, 0, 0, 0});
  return {22, data};
}

using Rgb = std::array<uint8_t, 3>;

struct TestPath {
  std::vector<Rgb> new_styles;
  uint32_t fill0 = 0, fill1 = 0;
  std::vector<std::pair<int32_t, int32_t>> points;
};

void PutSigned(BitWriter& w, int32_t v, int bits) { w.Put(uint32_t(v) & ((1u << bits) - 1u), bits); }

void PutStyles(BitWriter& w, const std::vector<Rgb>& fills) {
  w.Align();
  w.Put(uint32_t(fills.size()), 8);
  for (const Rgb& c : fills) w.Put(0, 8), w.Put(c[0], 8), w.Put(c[1], 8), w.Put(c[2], 8);
  w.Put(0, 8);
  w.Put(2, 4);
  w.Put(0, 4);
}

SwfTag DrawnShapeTag(uint16_t id, int x0, int x1, int y0, int y1, const std::vector<Rgb>& fills,
                     const std::vector<TestPath>& paths) {
  std::vector<uint8_t> data;
  PutLe16(data, id);
  const auto rect = RectBytes(x0, x1, y0, y1);
  data.insert(data.end(), rect.begin(), rect.end());
  BitWriter w;
  PutStyles(w, fills);
  for (const TestPath& path : paths) {
    if (!path.new_styles.empty()) {
      w.Put(0, 1);
      w.Put(0b10000, 5);
      PutStyles(w, path.new_styles);
    }
    w.Put(0, 1);
    w.Put(0b00111, 5);
    w.Put(16, 5);
    PutSigned(w, path.points[0].first, 16);
    PutSigned(w, path.points[0].second, 16);
    w.Put(path.fill0, 2);
    w.Put(path.fill1, 2);
    for (size_t i = 1; i <= path.points.size(); ++i) {
      const auto& from = path.points[i - 1];
      const auto& to = path.points[i % path.points.size()];
      w.Put(1, 1);
      w.Put(1, 1);
      w.Put(14, 4);
      w.Put(1, 1);
      PutSigned(w, to.first - from.first, 16);
      PutSigned(w, to.second - from.second, 16);
    }
  }
  w.Put(0, 6);
  data.insert(data.end(), w.out.begin(), w.out.end());
  return {22, data};
}

SwfTag DiscTag(uint16_t id, const Rgb& colour) {
  return DrawnShapeTag(id, 0, 1280, 0, 1279, {{0, 0, 0}},
                       {{{}, 1, 0, {{1280, 640}, {640, 1279}, {0, 640}, {640, 0}}},
                        {{colour}, 0, 1, {{1200, 640}, {640, 1200}, {80, 640}, {640, 80}}}});
}

SwfTag PillTag(uint16_t id) {
  return DrawnShapeTag(id, -10, 586, -10, 487, {{255, 255, 255}},
                       {{{}, 0, 1, {{0, 0}, {576, 0}, {576, 477}, {0, 477}}},
                        {{{0, 0, 0}}, 1, 0, {{-10, -10}, {586, -10}, {586, 487}, {-10, 487}}},
                        {{{255, 255, 255}}, 0, 1, {{20, 20}, {556, 20}, {556, 457}, {20, 457}}},
                        {{{0, 0, 0}}, 1, 0, {{300, 150}, {300, 350}, {450, 250}}}});
}

SwfTag TextTag(uint16_t id, const std::vector<std::pair<uint32_t, uint32_t>>& glyphs, std::optional<int16_t> x) {
  std::vector<uint8_t> data;
  PutLe16(data, id);
  const auto rect = RectBytes(0, 1280, 0, 1280);
  data.insert(data.end(), rect.begin(), rect.end());
  data.insert(data.end(), {0, 6, 11, uint8_t(x ? 0x8F : 0x8E)});
  PutLe16(data, 7);
  data.insert(data.end(), {0, 0, 0});
  if (x) PutLe16(data, uint16_t(*x));
  PutLe16(data, 200);
  PutLe16(data, 760);
  data.push_back(uint8_t(glyphs.size()));
  BitWriter w;
  for (const auto& [glyph, advance] : glyphs) w.Put(glyph, 6), w.Put(advance, 11);
  data.insert(data.end(), w.out.begin(), w.out.end());
  data.push_back(0);
  return {11, data};
}

SwfTag SpriteTag(uint16_t id, const std::vector<std::pair<uint16_t, uint16_t>>& places) {
  std::vector<uint8_t> data;
  PutLe16(data, id);
  PutLe16(data, 1);
  for (const auto& [depth, character] : places) {
    PutLe16(data, uint16_t(26 << 6 | 6));
    data.push_back(0x06);
    PutLe16(data, depth);
    PutLe16(data, character);
    data.push_back(0);
  }
  PutLe16(data, uint16_t(1 << 6));
  PutLe16(data, 0);
  return {39, data};
}

SwfTag ExportTag(const std::vector<std::pair<uint16_t, std::string>>& names) {
  std::vector<uint8_t> data;
  PutLe16(data, uint16_t(names.size()));
  for (const auto& [id, name] : names) {
    PutLe16(data, id);
    data.insert(data.end(), name.begin(), name.end());
    data.push_back(0);
  }
  return {56, data};
}

std::vector<uint8_t> GfxMovie(const std::vector<SwfTag>& tags) {
  std::vector<uint8_t> body = {0x00, 0x00, 0x18, 0x01, 0x00};
  for (const SwfTag& tag : tags) {
    PutLe16(body, uint32_t(tag.code) << 6 | 0x3F);
    PutBe32(body, 0);
    const uint32_t size = uint32_t(tag.data.size());
    for (int i = 0; i < 4; ++i) body[body.size() - 4 + i] = uint8_t(size >> (8 * i));
    body.insert(body.end(), tag.data.begin(), tag.data.end());
  }
  PutLe16(body, 0);
  std::vector<uint8_t> file = {'G', 'F', 'X', 8, 0, 0, 0, 0};
  file.insert(file.end(), body.begin(), body.end());
  for (int i = 0; i < 4; ++i) file[4 + i] = uint8_t(file.size() >> (8 * i));
  return file;
}

std::vector<SwfTag> ButtonTags() {
  return {ShapeTag(21, 0, 1280, 0, 1280),        DiscTag(49, {176, 140, 0}),
          DiscTag(52, {30, 80, 180}),            DiscTag(55, {170, 20, 20}),
          DiscTag(58, {76, 150, 4}),             PillTag(33),
          ShapeTag(42, 0, 1280, 0, 640),         TextTag(50, {{57, 500}}, 100),
          TextTag(53, {{56, 500}}, 100),         TextTag(56, {{34, 500}}, 100),
          TextTag(59, {{33, 500}}, 100),         TextTag(47, {{44, 400}, {34, 420}}, std::nullopt),
          TextTag(45, {{44, 400}, {52, 380}}, 100), TextTag(43, {{50, 430}, {34, 420}}, 100),
          TextTag(39, {{50, 430}, {52, 380}}, 100), SpriteTag(34, {{4, 33}}),
          SpriteTag(60, {{2, 58}, {3, 59}}),     SpriteTag(57, {{2, 55}, {3, 56}}),
          SpriteTag(54, {{2, 52}, {3, 53}}),     SpriteTag(51, {{2, 49}, {3, 50}}),
          SpriteTag(48, {{1, 21}, {2, 42}, {4, 47}}), SpriteTag(46, {{1, 21}, {2, 42}, {4, 45}}),
          SpriteTag(44, {{1, 21}, {2, 42}, {4, 43}}), SpriteTag(40, {{1, 21}, {2, 42}, {4, 39}}),
          SpriteTag(36, {{1, 21}, {2, 34}}),     SpriteTag(35, {{1, 21}, {2, 34}}),
          ExportTag({{60, "button_30"}, {57, "button_31"}, {54, "button_32"}, {51, "button_33"}, {48, "button_34"},
                     {46, "button_35"}, {44, "button_36"}, {40, "button_37"}, {36, "button_38"}, {35, "button_39"}})};
}

std::vector<SwfTag> ParseGfx(const std::vector<uint8_t>& gfx) {
  CHECK(gfx.size() > 8 && gfx[0] == 'G' && gfx[1] == 'F' && gfx[2] == 'X');
  CHECK((uint32_t(gfx[4]) | uint32_t(gfx[5]) << 8 | uint32_t(gfx[6]) << 16 | uint32_t(gfx[7]) << 24) == gfx.size());
  BitReader r{std::span<const uint8_t>(gfx).subspan(8)};
  const int bits = int(r.Get(5));
  r.Get(4 * bits);
  r.Align();
  size_t at = 8 + r.Byte() + 4;
  std::vector<SwfTag> tags;
  while (true) {
    const uint32_t head = uint32_t(gfx[at]) | uint32_t(gfx[at + 1]) << 8;
    at += 2;
    uint32_t size = head & 0x3F;
    if (size == 0x3F) {
      size = uint32_t(gfx[at]) | uint32_t(gfx[at + 1]) << 8 | uint32_t(gfx[at + 2]) << 16 | uint32_t(gfx[at + 3]) << 24;
      at += 4;
    }
    tags.push_back({uint16_t(head >> 6), std::vector<uint8_t>(gfx.begin() + at, gfx.begin() + at + size)});
    at += size;
    if ((head >> 6) == 0) break;
  }
  CHECK(at == gfx.size());
  return tags;
}

uint16_t TagId(const SwfTag& tag) { return uint16_t(tag.data[0] | tag.data[1] << 8); }

const SwfTag* FindTag(const std::vector<SwfTag>& tags, uint16_t id, size_t* index = nullptr) {
  for (size_t i = 0; i < tags.size(); ++i)
    if ((tags[i].code == 2 || tags[i].code == 22 || tags[i].code == 32 || tags[i].code == 11 ||
         tags[i].code == 39) &&
        TagId(tags[i]) == id) {
      if (index) *index = i;
      return &tags[i];
    }
  return nullptr;
}

uint16_t PlacedAt(const SwfTag& sprite, uint16_t depth) {
  size_t at = 4;
  while (at + 2 <= sprite.data.size()) {
    const uint32_t head = uint32_t(sprite.data[at]) | uint32_t(sprite.data[at + 1]) << 8;
    at += 2;
    uint32_t size = head & 0x3F;
    if (size == 0x3F) {
      size = uint32_t(sprite.data[at]) | uint32_t(sprite.data[at + 1]) << 8 | uint32_t(sprite.data[at + 2]) << 16 |
             uint32_t(sprite.data[at + 3]) << 24;
      at += 4;
    }
    const uint8_t* body = sprite.data.data() + at;
    if ((head >> 6) == 26 && (body[0] & 2) && uint16_t(body[1] | body[2] << 8) == depth)
      return uint16_t(body[3] | body[4] << 8);
    at += size;
  }
  return 0;
}

struct ScannedPath {
  std::vector<Rgb> styles;
  uint32_t fill0, fill1;
  int edges;
};

std::vector<Rgb> ReadStyles(BitReader& r, int* fill_bits) {
  r.Align();
  std::vector<Rgb> fills(r.Get(8));
  for (Rgb& c : fills) {
    CHECK(r.Get(8) == 0);
    c = {uint8_t(r.Get(8)), uint8_t(r.Get(8)), uint8_t(r.Get(8))};
  }
  CHECK(r.Get(8) == 0);
  *fill_bits = int(r.Get(4));
  CHECK(r.Get(4) == 0);
  return fills;
}

std::vector<ScannedPath> ShapePaths(const SwfTag& shape) {
  CHECK(shape.code == 2 || shape.code == 22);
  BitReader r{shape.data};
  r.Get(16);
  const int rect_bits = int(r.Get(5));
  r.Get(4 * rect_bits);
  int fill_bits = 0;
  std::vector<Rgb> styles = ReadStyles(r, &fill_bits);
  std::vector<ScannedPath> paths;
  while (true) {
    if (r.Get(1) == 0) {
      const uint32_t flags = r.Get(5);
      if (!flags) break;
      uint32_t fill0 = 0, fill1 = 0;
      if (flags & 1) {
        const int bits = int(r.Get(5));
        r.Signed(bits);
        r.Signed(bits);
      }
      if (flags & 2) fill0 = r.Get(fill_bits);
      if (flags & 4) fill1 = r.Get(fill_bits);
      CHECK(!(flags & 8));
      if (flags & 16) styles = ReadStyles(r, &fill_bits);
      if (flags & 1) paths.push_back({styles, fill0, fill1, 0});
      continue;
    }
    const bool straight = r.Get(1);
    const int bits = int(r.Get(4)) + 2;
    if (straight) {
      if (r.Get(1)) r.Signed(bits), r.Signed(bits);
      else r.Get(1), r.Signed(bits);
    } else {
      for (int i = 0; i < 4; ++i) r.Signed(bits);
    }
    ++paths.back().edges;
  }
  return paths;
}

std::pair<std::vector<uint32_t>, int> TextGlyphs(const SwfTag& text) {
  BitReader r{text.data};
  r.Get(16);
  const int bits = int(r.Get(5));
  r.Get(4 * bits);
  r.Align();
  CHECK(r.Get(1) == 0 && r.Get(1) == 0);
  const int translate_bits = int(r.Get(5));
  r.Signed(translate_bits);
  r.Signed(translate_bits);
  r.Align();
  const int glyph_bits = int(r.Get(8));
  const int advance_bits = int(r.Get(8));
  const uint32_t flags = r.Get(8);
  CHECK((flags & 0xFE) == 0x8E);
  r.Get(16);
  r.Get(24);
  const uint32_t x_raw = flags & 1 ? r.Get(16) : 0;
  const int x = int16_t(uint16_t((x_raw >> 8) | (x_raw << 8)));
  r.Get(32);
  const uint32_t count = r.Get(8);
  std::vector<uint32_t> glyphs;
  for (uint32_t i = 0; i < count; ++i) {
    glyphs.push_back(r.Get(glyph_bits));
    r.Signed(advance_bits);
  }
  return {glyphs, x};
}

void test_switch_buttons_texts() {
  const auto out = gtav::menu::SwitchButtonsMovie(GfxMovie(ButtonTags()));
  CHECK(out);
  const auto tags = ParseGfx(*out);
  const std::vector<std::tuple<uint16_t, std::vector<uint32_t>, int>> expected = {
      {47, {44}, 210}, {45, {58, 44}, 80}, {43, {50}, 310}, {39, {58, 50}, 80}};
  for (const auto& [id, glyphs, x] : expected) {
    const auto [got, got_x] = TextGlyphs(*FindTag(tags, id));
    CHECK(got == glyphs);
    CHECK(std::abs(got_x - x) <= 1);
  }
  for (uint16_t id : {50, 53, 56, 59}) CHECK(TextGlyphs(*FindTag(tags, id)).first.size() == 1);
}

void test_switch_buttons_faces() {
  const auto in = ButtonTags();
  const auto out = gtav::menu::SwitchButtonsMovie(GfxMovie(in));
  CHECK(out);
  const auto tags = ParseGfx(*out);
  const std::array<std::pair<uint16_t, uint16_t>, 4> faces = {{{60, 58}, {57, 55}, {54, 52}, {51, 49}}};
  std::vector<uint16_t> seen;
  for (const auto& [sprite_id, original_id] : faces) {
    size_t sprite_at = 0, shape_at = 0;
    const SwfTag* sprite = FindTag(tags, sprite_id, &sprite_at);
    const uint16_t placed = PlacedAt(*sprite, 2);
    CHECK(placed != original_id && std::find(seen.begin(), seen.end(), placed) == seen.end());
    seen.push_back(placed);
    const SwfTag* shape = FindTag(tags, placed, &shape_at);
    CHECK(shape && shape_at < sprite_at);
    const auto restyled = ShapePaths(*shape);
    const auto original = ShapePaths(*FindTag(in, original_id));
    CHECK(restyled.size() == original.size());
    for (size_t i = 0; i < original.size(); ++i) {
      CHECK(restyled[i].edges == original[i].edges && restyled[i].fill0 == original[i].fill0 &&
            restyled[i].fill1 == original[i].fill1 && restyled[i].styles.size() == original[i].styles.size());
      for (size_t k = 0; k < original[i].styles.size(); ++k)
      {
        const Rgb want = original[i].styles[k] == Rgb{0, 0, 0} ? Rgb{0, 0, 0} : Rgb{255, 255, 255};
        CHECK(restyled[i].styles[k] == want);
      }
    }
    CHECK(PlacedAt(*sprite, 3) == original_id + 1);
  }
}

void test_switch_buttons_plus_minus() {
  const auto in = ButtonTags();
  const auto out = gtav::menu::SwitchButtonsMovie(GfxMovie(in));
  CHECK(out);
  const auto tags = ParseGfx(*out);
  const auto original = ShapePaths(*FindTag(in, 33));
  const std::array<std::pair<uint16_t, int>, 2> buttons = {{{36, 12}, {35, 4}}};
  std::vector<uint16_t> seen;
  for (const auto& [sprite_id, edges] : buttons) {
    size_t sprite_at = 0, shape_at = 0;
    const SwfTag* sprite = FindTag(tags, sprite_id, &sprite_at);
    const uint16_t placed = PlacedAt(*sprite, 2);
    CHECK(placed != 34 && placed != 33 && std::find(seen.begin(), seen.end(), placed) == seen.end());
    seen.push_back(placed);
    const SwfTag* shape = FindTag(tags, placed, &shape_at);
    CHECK(shape && shape_at < sprite_at);
    const auto paths = ShapePaths(*shape);
    CHECK(paths.size() == original.size());
    for (size_t i = 0; i + 1 < original.size(); ++i)
      CHECK(paths[i].edges == original[i].edges && paths[i].styles == original[i].styles);
    CHECK(paths.back().edges == edges);
    const std::vector<Rgb> black = {Rgb{0, 0, 0}};
    CHECK(paths.back().styles == black);
    CHECK(paths.back().fill0 == 1 || paths.back().fill1 == 1);
  }
  CHECK(PlacedAt(*FindTag(tags, 48), 2) == 42);
}

void test_switch_buttons_needs_exports() {
  auto tags = ButtonTags();
  tags.back() = ExportTag({{60, "button_30"}, {57, "button_31"}, {54, "button_32"}, {51, "button_33"},
                           {48, "button_34"}, {46, "button_35"}, {44, "button_36"}, {40, "button_37"},
                           {36, "button_38"}});
  CHECK(!gtav::menu::SwitchButtonsMovie(GfxMovie(tags)));
  auto twice = ButtonTags();
  for (SwfTag& tag : twice)
    if (tag.code == 39 && TagId(tag) == 60) tag = SpriteTag(60, {{2, 58}, {3, 59}, {5, 55}});
  CHECK(!gtav::menu::SwitchButtonsMovie(GfxMovie(twice)));
  const std::vector<uint8_t> not_gfx = {'C', 'F', 'X', 8, 8, 0, 0, 0};
  CHECK(!gtav::menu::SwitchButtonsMovie(not_gfx));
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

std::vector<uint8_t> ProfileBlob(std::initializer_list<std::pair<uint32_t, uint32_t>> settings) {
  std::vector<uint8_t> blob;
  for (const auto& [id, value] : settings)
    for (const uint32_t word : {id, value})
      for (int shift = 24; shift >= 0; shift -= 8) blob.push_back(uint8_t(word >> shift));
  return blob;
}

void test_profile_language() {
  CHECK(gtav::menu::ProfileLanguage(ProfileBlob({{0, 0}, {205, 1}, {206, 7}, {300, 9}})) == 12u);
  CHECK(gtav::menu::ProfileLanguage(ProfileBlob({{206, 0}})) == 1u);
  CHECK(gtav::menu::ProfileLanguage(ProfileBlob({{206, 1}})) == 4u);
  CHECK(gtav::menu::ProfileLanguage(ProfileBlob({{206, 2}})) == 3u);
  CHECK(gtav::menu::ProfileLanguage(ProfileBlob({{206, 6}})) == 11u);
  CHECK(gtav::menu::ProfileLanguage(ProfileBlob({{206, 11}})) == 5u);
  CHECK(!gtav::menu::ProfileLanguage(ProfileBlob({{206, 10}})));
  CHECK(!gtav::menu::ProfileLanguage(ProfileBlob({{206, 12}})));
  CHECK(!gtav::menu::ProfileLanguage(ProfileBlob({{205, 7}})));
  CHECK(!gtav::menu::ProfileLanguage({}));
  std::vector<uint8_t> cut = ProfileBlob({{0, 0}, {206, 7}});
  cut.pop_back();
  CHECK(!gtav::menu::ProfileLanguage(cut));
}

void test_xma_loop_fields() {
  std::mt19937 rng(463);
  for (int round = 0; round < 2000; ++round) {
    alignas(64) uint32_t ctx[16], before[16], loop_bits[16] = {};
    for (uint32_t& w : ctx) w = rng();
    std::memcpy(before, ctx, sizeof(ctx));
    const uint32_t start = rng() & 0x3FFFFFF, end = rng() & 0x3FFFFFF, count = rng() & 0xFF, se = rng() & 3,
                   sk = rng() & 7;
    rex::audio::SetContextLoopFields(ctx, start, end, count, se, sk);
    const rex::audio::XMA_CONTEXT_DATA d(ctx);
    CHECK(d.loop_start == start && d.loop_end == end && d.loop_count == count && d.loop_subframe_end == se &&
          d.loop_subframe_skip == sk);
    rex::audio::SetContextLoopFields(loop_bits, 0x3FFFFFF, 0x3FFFFFF, 0xFF, 3, 7);
    for (int i = 0; i < 16; ++i) CHECK(((ctx[i] ^ before[i]) & ~loop_bits[i]) == 0);
  }
}

void test_fold_drops_bad_channels() {
  constexpr size_t n = 8;
  float clean[6 * n], dirty[6 * n];
  for (size_t c = 0; c < 6; ++c)
    for (size_t s = 0; s < n; ++s) clean[c * n + s] = 0.01f * float(c + 1) + 0.001f * float(s);
  std::memcpy(dirty, clean, sizeof(clean));
  dirty[2 * n + 1] = std::numeric_limits<float>::quiet_NaN();
  dirty[4 * n + 2] = std::numeric_limits<float>::infinity();
  clean[2 * n + 1] = 0.0f;
  clean[4 * n + 2] = 0.0f;
  for (float& v : clean) v = rex::byte_swap(v);
  for (float& v : dirty) v = rex::byte_swap(v);
  const rex::audio::StereoFold fold{0.7f, 0.3f, 0.5f, 0.6f};
  float want[2 * n] = {}, got[2 * n] = {};
  rex::audio::conversion::sequential_6_BE_fold_add_interleaved_2_LE(want, clean, n, fold, 1.0f);
  rex::audio::conversion::sequential_6_BE_fold_add_interleaved_2_LE(got, dirty, n, fold, 1.0f);
  for (size_t i = 0; i < 2 * n; ++i) CHECK(std::isfinite(got[i]) && std::fabs(got[i] - want[i]) < 1e-6f);
}

#define VMX_MADD(a, b, c) simde_mm_fmadd_ps(a, b, c)
#define VMX_NMSUB(a, b, c) simde_mm_xor_ps(simde_mm_fmadd_ps(a, b, simde_mm_xor_ps(c, sign)), sign)

void test_vmx_madd_rounds_once() {
  const simde__m128 sign = simde_mm_castsi128_ps(simde_mm_set1_epi32(int(0x80000000)));
  const float a = 1.0f + std::ldexp(1.0f, -12);
  alignas(16) float va[4] = {a, a, 2.0f, 3.0f}, vb[4] = {a, a, 3.0f, 0.5f};
  alignas(16) float vc[4] = {-(1.0f + std::ldexp(1.0f, -11)), 1.0f + std::ldexp(1.0f, -11), 6.0f, 1.5f};
  alignas(16) float madd[4], nmsub[4];
  const simde__m128 A = simde_mm_load_ps(va), B = simde_mm_load_ps(vb), C = simde_mm_load_ps(vc);
  simde_mm_store_ps(madd, VMX_MADD(A, B, C));
  simde_mm_store_ps(nmsub, VMX_NMSUB(A, B, C));
  CHECK(madd[0] == std::ldexp(1.0f, -24));
  CHECK(nmsub[1] == -std::ldexp(1.0f, -24));
  CHECK(madd[2] == 12.0f && nmsub[2] == 0.0f && std::signbit(nmsub[2]));
  CHECK(madd[3] == 3.0f && nmsub[3] == 0.0f && std::signbit(nmsub[3]));
}

void test_timer_skips_missed_intervals() {
  std::atomic<int> calls{0};
  auto item = rex::thread::QueueTimerRecurring(
      [&calls](void*) {
        if (calls.fetch_add(1) == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1500));
      },
      nullptr, std::chrono::steady_clock::now(), std::chrono::milliseconds(10));
  std::this_thread::sleep_for(std::chrono::milliseconds(1700));
  item.lock()->Disarm();
  CHECK(calls.load() < 40);
}

void test_clock_cuts_a_nap() {
  using rex::chrono::Clock;
  const double frequency = double(Clock::guest_tick_frequency());
  uint64_t before = Clock::QueryGuestTickCount();
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  uint64_t after = Clock::QueryGuestTickCount();
  const double short_gap = double(after - before) / frequency;
  before = after;
  std::this_thread::sleep_for(std::chrono::milliseconds(600));
  after = Clock::QueryGuestTickCount();
  const double nap = double(after - before) / frequency;
  CHECK(short_gap > 0.045 && short_gap < 0.2);
  CHECK(nap > 0.24 && nap < 0.27);
}

void test_save_set_aside_until_closed() {
  using rex::X_RESULT;
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "gtav_nx_content_test";
  std::error_code ec;
  fs::remove_all(root, ec);
  rex::system::xam::XCONTENT_AGGREGATE_DATA data{};
  data.content_type = rex::system::XContentType::kSavedGame;
  data.title_id = 0x12345678;
  data.xuid = 0x1234;
  data.set_file_name("SAVE0");
  const fs::path package = root / "0000000000001234" / "12345678" / "00000001" / "SAVE0";
  auto write = [&](const char* text) {
    fs::create_directories(package);
    std::ofstream(package / "data", std::ios::binary) << text;
  };
  auto read = [&] {
    std::ifstream in(package / "data", std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  };
  write("old");
  {
    rex::system::xam::ContentManager content(nullptr, root);
    CHECK(content.SetAsideContent(0x1234, data) == X_ERROR_SUCCESS);
    CHECK(!fs::exists(package));
    CHECK(!content.ContentExists(0x1234, data));
    write("unfinished");
  }
  {
    rex::system::xam::ContentManager content(nullptr, root);
    CHECK(content.ContentExists(0x1234, data));
    CHECK(read() == "old");
    CHECK(content.DeleteContent(0x1234, data) == X_ERROR_SUCCESS);
    CHECK(!content.ContentExists(0x1234, data));
  }
  fs::remove_all(root, ec);
}

void test_range_cache_keeps_devices_apart() {
  using rex::X_STATUS;
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "gtav_nx_range_test";
  std::error_code ec;
  fs::remove_all(root, ec);
  rex::cvar::SetFlagByName("masseffect_io_window_kb", "0");
  rex::cvar::SetFlagByName("masseffect_io_ranges_mb", "64");
  rex::cvar::SetFlagByName("masseffect_io_ranges_min_kb", "32");
  constexpr size_t kSize = 64 * 1024;
  auto read_first = [&](const char* name, uint8_t fill) {
    const fs::path dir = root / name;
    fs::create_directories(dir);
    std::ofstream(dir / "part.rpf", std::ios::binary) << std::string(kSize, char(fill));
    rex::filesystem::HostPathDevice device(std::string("\\Device\\") + name, dir, true);
    CHECK(device.Initialize());
    rex::filesystem::File* file = nullptr;
    CHECK(device.ResolvePath("part.rpf")->Open(rex::filesystem::FileAccess::kFileReadData, &file) ==
          X_STATUS_SUCCESS);
    std::vector<uint8_t> buffer(kSize);
    size_t read = 0;
    CHECK(file->ReadSync(buffer, 0, &read) == X_STATUS_SUCCESS);
    file->Destroy();
    return read == kSize ? buffer[kSize - 1] : uint8_t(0);
  };
  CHECK(read_first("A", 0x11) == 0x11);
  CHECK(read_first("B", 0x22) == 0x22);
  rex::cvar::SetFlagByName("masseffect_io_ranges_mb", "0");
  fs::remove_all(root, ec);
}

void test_package_device_writes_no_index() {
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "gtav_nx_index_test";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root / "00000002" / "PKG");
  std::ofstream(root / "00000002" / "PKG" / "part.rpf", std::ios::binary) << "data";
  rex::filesystem::HostPathDevice device("\\Device\\Content\\1\\", root / "00000002" / "PKG", true,
                                         true, false);
  CHECK(device.Initialize());
  CHECK(device.ResolvePath("part.rpf") != nullptr);
  CHECK(!fs::exists(root / "00000002" / "cache"));
  fs::remove_all(root, ec);
}

void test_gamer_name() {
  CHECK(rex::GamerName("") == "User");
  CHECK(rex::GamerName("Adil") == "Adil");
  CHECK(rex::GamerName("ABCDEFGHIJKLMNO") == "ABCDEFGHIJKLMNO");
  CHECK(rex::GamerName("ABCDEFGHIJKLMNOPQ") == "ABCDEFGHIJKLMNO");
  CHECK(rex::GamerName("\xD0\x90\xD0\xB4\xD0\xB8\xD0\xBB\xD1\x8C\xD0\xB6\xD0\xB0\xD0\xBD") ==
        "\xD0\x90\xD0\xB4\xD0\xB8\xD0\xBB\xD1\x8C\xD0\xB6\xD0\xB0");
  CHECK(rex::GamerName("abcdefghijklmn\xE2\x82\xAC") == "abcdefghijklmn");
  CHECK(rex::GamerName("abcdefghijklm\xE2\x82\xAC") == "abcdefghijklm");
}

}  // namespace

void test_packed_mips_sit_on_4k_levels() {
  const uint32_t words[6] = {0x8080C802, 0x173BE002, 0x0007E03F, 0x00A81400, 0x00000103, 0x173BCA10};
  gtav::native::GuestMip mips[16];
  CHECK(gtav::native::LocateGuestMips(words, mips) == 5);
  CHECK(mips[0].address == 0x173BE000);
  CHECK(mips[1].address == 0x173BC000 && mips[1].pitch_blocks == 32 && mips[1].x_blocks == 0);
  CHECK(mips[2].address == 0x173BD000 && mips[2].x_blocks == 16 && mips[2].y_blocks == 0);
  CHECK(mips[3].address == 0x173BD000 && mips[3].x_blocks == 8 && mips[3].y_blocks == 0);
  CHECK(mips[4].address == 0x173BD000 && mips[4].x_blocks == 4 && mips[4].y_blocks == 0);
  uint32_t ranges[4];
  CHECK(gtav::native::GuestTextureRanges(words, ranges));
  CHECK(ranges[2] == 0x173BC000 && ranges[2] + ranges[3] > 0x173BD000);
}

void test_packed_base_keeps_its_mips_at_the_base() {
  const uint32_t words[6] = {0x80400002, 0x10000086, 0x0001E00F, 0x00000000, 0x00000100, 0x10002A00};
  gtav::native::GuestMip mips[16];
  CHECK(gtav::native::LocateGuestMips(words, mips) == 5);
  CHECK(mips[0].address == 0x10000000 && mips[0].x_blocks == 16 && mips[0].y_blocks == 0);
  CHECK(mips[1].address == 0x10000000 && mips[1].x_blocks == 8 && mips[1].y_blocks == 0);
  CHECK(mips[4].address == 0x10000000 && mips[4].x_blocks == 0 && mips[4].y_blocks == 4);
  const uint32_t no_mip_address[6] = {0x80400002, 0x10000086, 0x0001E00F, 0x00000000, 0x00000100, 0x00000A00};
  CHECK(gtav::native::LocateGuestMips(no_mip_address, mips) == 5);
  CHECK(mips[2].address == 0x10000000 && mips[2].x_blocks == 4 && mips[2].y_blocks == 0);
}

void test_guest_texel_copy_leaves_the_rest_of_the_block_alone() {
  struct Case {
    uint32_t width, height, bpp_log2;
    bool linear;
  };
  const Case cases[] = {{1, 1, 3, false},  {1, 1, 3, true},    {1, 1, 2, false},   {16, 9, 3, false},
                        {40, 23, 3, false}, {40, 23, 2, true},  {40, 23, 1, false},  {33, 65, 2, false},
                        {128, 128, 2, true}, {128, 128, 2, false}, {96, 64, 3, false}, {100, 32, 0, false}};
  for (const Case& c : cases) {
    const uint32_t pitch = (c.width + 31) & ~31u;
    const size_t size = size_t(pitch) * ((c.height + 31) & ~31u) << c.bpp_log2;
    std::vector<uint8_t> block(size, 0xAA), from(size, 0x55), texel(size, 0);
    for (uint32_t y = 0; y < c.height; y++)
      for (uint32_t x = 0; x < c.width; x++) {
        const size_t at = c.linear ? (size_t(y) * pitch + x) << c.bpp_log2
                                   : size_t(rex::graphics::texture_util::GetTiledOffset2D(int32_t(x), int32_t(y), pitch,
                                                                                          c.bpp_log2));
        CHECK(at + (size_t(1) << c.bpp_log2) <= size);
        std::fill_n(texel.begin() + at, size_t(1) << c.bpp_log2, uint8_t(1));
      }
    CHECK(size_t(std::count(texel.begin(), texel.end(), uint8_t(1))) == (size_t(c.width) * c.height << c.bpp_log2));
    gtav::native::CopyGuestTexels(block.data(), from.data(), c.width, c.height, pitch, c.bpp_log2, c.linear);
    for (size_t i = 0; i < size; i++) CHECK(block[i] == (texel[i] ? 0x55 : 0xAA));
  }
}

void test_range_cache_gives_memory_back() {
  using rex::X_STATUS;
  namespace fs = std::filesystem;
  const fs::path root = fs::temp_directory_path() / "gtav_nx_range_trim_test";
  std::error_code ec;
  fs::remove_all(root, ec);
  fs::create_directories(root);
  rex::cvar::SetFlagByName("masseffect_io_window_kb", "0");
  rex::cvar::SetFlagByName("masseffect_io_ranges_mb", "64");
  rex::cvar::SetFlagByName("masseffect_io_ranges_min_kb", "32");
  rex::filesystem::TrimRangeCache(~0ull);
  constexpr size_t kSize = 64 * 1024;
  std::ofstream(root / "part.rpf", std::ios::binary) << std::string(kSize, char(0x33));
  rex::filesystem::HostPathDevice device("\\Device\\T", root, true);
  CHECK(device.Initialize());
  rex::filesystem::File* file = nullptr;
  CHECK(device.ResolvePath("part.rpf")->Open(rex::filesystem::FileAccess::kFileReadData, &file) == X_STATUS_SUCCESS);
  std::vector<uint8_t> buffer(kSize);
  size_t read = 0;
  CHECK(file->ReadSync(buffer, 0, &read) == X_STATUS_SUCCESS);
  file->Destroy();
  CHECK(rex::filesystem::TrimRangeCache(1) == kSize);
  CHECK(rex::filesystem::TrimRangeCache(1) == 0);
  rex::cvar::SetFlagByName("masseffect_io_ranges_mb", "0");
  fs::remove_all(root, ec);
}

constexpr size_t kXmaCacheLimit = size_t(256) << 20;

void AddXmaFrame(rex::audio::XmaFrameCache& cache, uint32_t id) {
  uint8_t packet[32] = {}, pcm[64] = {};
  std::memcpy(packet, &id, sizeof(id));
  cache.Add(kXmaCacheLimit, id + 1, 1, packet, 0, packet, sizeof(packet), pcm, sizeof(pcm));
}

rex::audio::XmaFrameNode* FindXmaFrame(rex::audio::XmaFrameCache& cache, uint32_t id) {
  uint8_t packet[32] = {};
  std::memcpy(packet, &id, sizeof(id));
  return cache.Find(id + 1, 1, packet, 0, packet, sizeof(packet), 64);
}

void test_xma_cache_evicts_the_oldest_frame_not_asked_for() {
  rex::audio::XmaFrameCache cache;
  for (uint32_t id = 0; id < 3; ++id) AddXmaFrame(cache, id);
  FindXmaFrame(cache, 0)->referenced = 1;
  CHECK(cache.Trim(1) > 0);
  CHECK(cache.live == 2);
  CHECK(FindXmaFrame(cache, 0) && !FindXmaFrame(cache, 1) && FindXmaFrame(cache, 2));
  AddXmaFrame(cache, 3);
  CHECK(cache.Trim(1) > 0);
  CHECK(FindXmaFrame(cache, 0) && !FindXmaFrame(cache, 2) && FindXmaFrame(cache, 3));
}

constexpr size_t kArenaMb = size_t(1) << 20;

void FillArena(gtav::native::ByteArena& arena, size_t bytes, uint32_t piece) {
  for (size_t done = 0; done < bytes; done += piece) {
    uint32_t at;
    arena.Grow(piece, &at);
  }
}

void test_frame_arena_keeps_pieces_in_place_while_it_grows() {
  gtav::native::ByteArena arena;
  constexpr uint32_t kPiece = 48 * 1024, kPieces = 1000;
  std::vector<std::pair<uint32_t, uint8_t*>> pieces;
  pieces.reserve(kPieces);
  for (uint32_t i = 0; i < kPieces; ++i) {
    uint32_t at;
    uint8_t* p = arena.Grow(kPiece, &at);
    std::memset(p, int(i & 0xFF), kPiece);
    pieces.emplace_back(at, p);
  }
  CHECK(arena.size() == size_t(kPiece) * kPieces);
  bool in_place = true, intact = true;
  for (uint32_t i = 0; i < kPieces; ++i) {
    const uint8_t* now = arena.At(pieces[i].first);
    in_place = in_place && now == pieces[i].second;
    intact = intact && now[0] == uint8_t(i) && now[kPiece - 1] == uint8_t(i);
  }
  CHECK(in_place);
  CHECK(intact);
}

void test_frame_arena_asks_the_allocator_for_one_megabyte_at_a_time() {
  gtav::native::ByteArena arena;
  t_new_largest = 0;
  FillArena(arena, 40 * kArenaMb, 16 * 1024);
  CHECK(t_new_largest <= kArenaMb);
}

void test_frame_arena_gives_a_large_piece_one_run_of_bytes() {
  gtav::native::ByteArena arena;
  constexpr uint32_t kLarge = 3 * 1024 * 1024 + 512 * 1024;
  uint32_t small_at, large_at, after_at;
  std::memset(arena.Grow(1000, &small_at), 1, 1000);
  uint8_t* large = arena.Grow(kLarge, &large_at);
  for (uint32_t i = 0; i < kLarge; ++i) large[i] = uint8_t(i * 7);
  std::memset(arena.Grow(1000, &after_at), 2, 1000);
  bool intact = arena.At(large_at) == large;
  for (uint32_t i = 0; i < kLarge && intact; i += 4099) intact = arena.At(large_at + i)[0] == uint8_t(i * 7);
  CHECK(intact);
  CHECK(arena.At(small_at)[999] == 1 && arena.At(after_at)[0] == 2 && arena.At(after_at)[999] == 2);
  arena.Recycle();
  t_new_calls = 0;
  arena.Grow(1000, &small_at);
  arena.Grow(kLarge, &large_at);
  CHECK(t_new_calls == 0);
}

void test_frame_arena_recycle_keeps_its_blocks_for_the_next_frame() {
  gtav::native::ByteArena arena;
  FillArena(arena, 20 * kArenaMb, 16 * 1024);
  arena.Recycle();
  CHECK(arena.size() == 0);
  t_new_calls = 0;
  FillArena(arena, 20 * kArenaMb, 16 * 1024);
  CHECK(t_new_calls == 0);
}

void test_frame_arena_gives_memory_back_without_asking_for_any() {
  const int64_t base = gtav::native::g_arena_bytes.load();
  {
    gtav::native::ByteArena arena;
    FillArena(arena, 40 * kArenaMb, 16 * 1024);
    arena.Recycle();
    CHECK(gtav::native::g_arena_bytes.load() - base >= int64_t(40 * kArenaMb));
    size_t asked = 0;
    for (int frame = 0; frame < 400; ++frame) {
      FillArena(arena, 4096, 4096);
      t_new_calls = 0;
      arena.Recycle();
      asked += t_new_calls;
    }
    CHECK(asked == 0);
    CHECK(gtav::native::g_arena_bytes.load() - base <= int64_t(4 * kArenaMb));
  }
  CHECK(gtav::native::g_arena_bytes.load() == base);
}

void test_frame_arena_rewind_takes_back_the_pieces_after_a_mark() {
  gtav::native::ByteArena arena;
  uint32_t first, next;
  std::memset(arena.Grow(1000, &first), 5, 1000);
  const gtav::native::ByteArena::Position mark = arena.Mark();
  FillArena(arena, 3 * kArenaMb, 16 * 1024);
  arena.Rewind(mark);
  CHECK(arena.size() == 1000);
  arena.Grow(16, &next);
  CHECK(next == first + 1000);
  CHECK(arena.At(first)[0] == 5 && arena.At(first)[999] == 5);
  t_new_calls = 0;
  FillArena(arena, 3 * kArenaMb, 16 * 1024);
  CHECK(t_new_calls == 0);
}

void test_frame_arena_keeps_its_pieces_when_a_block_is_refused() {
  gtav::native::ByteArena arena;
  uint32_t first, at;
  std::memset(arena.Grow(1000, &first), 9, 1000);
  bool threw = false;
  t_new_budget = 0;
  try {
    FillArena(arena, 4 * kArenaMb, 64 * 1024);
  } catch (const std::bad_alloc&) {
    threw = true;
  }
  t_new_budget = -1;
  CHECK(threw);
  CHECK(arena.At(first)[0] == 9 && arena.At(first)[999] == 9);
  std::memset(arena.Grow(1000, &at), 3, 1000);
  CHECK(arena.At(at)[999] == 3 && arena.At(first)[999] == 9);
}

void test_frame_arena_does_not_ask_again_for_what_was_refused() {
  gtav::native::ByteArena arena;
  uint32_t at;
  constexpr uint32_t kLarge = 3 * 1024 * 1024;
  auto refused = [&](uint32_t size) {
    try {
      arena.Grow(size, &at);
    } catch (const std::bad_alloc&) {
      return true;
    }
    return false;
  };
  t_new_refuse_from = 2 * kArenaMb;
  CHECK(refused(kLarge));
  t_new_calls = 0;
  int again = 0;
  for (int i = 0; i < 50; ++i) again += refused(kLarge);
  CHECK(again == 50);
  CHECK(t_new_calls == 0);
  FillArena(arena, 2 * kArenaMb, 64 * 1024);
  CHECK(t_new_calls > 0);
  t_new_refuse_from = ~size_t(0);
  arena.Recycle();
  CHECK(!refused(kLarge));
}

void test_frame_arena_keeps_every_piece_through_random_frames() {
  gtav::native::ByteArena arena;
  std::mt19937 rng(20261205);
  struct Piece {
    uint32_t at, size;
    uint8_t seed;
  };
  auto fill = [](uint8_t* p, uint32_t size, uint8_t seed) {
    for (uint32_t i = 0; i < size; i += 61) p[i] = uint8_t(seed + i);
    p[size - 1] = uint8_t(seed ^ 0x5A);
  };
  auto holds = [](const uint8_t* p, uint32_t size, uint8_t seed) {
    for (uint32_t i = 0; i + 1 < size; i += 61)
      if (p[i] != uint8_t(seed + i)) return false;
    return p[size - 1] == uint8_t(seed ^ 0x5A);
  };
  bool intact = true, apart = true;
  for (int frame = 0; frame < 60; ++frame) {
    std::vector<Piece> pieces;
    const int count = 200 + int(rng() % 400);
    for (int i = 0; i < count; ++i) {
      const bool rewind = rng() % 16 == 0;
      const gtav::native::ByteArena::Position mark = arena.Mark();
      const size_t kept = pieces.size();
      const int burst = rewind ? 1 + int(rng() % 40) : 1;
      for (int b = 0; b < burst; ++b) {
        const uint32_t roll = rng() % 100;
        const uint32_t size = roll < 80 ? 16 + rng() % 8192 : roll < 97 ? 8192 + rng() % 300000 : 900000 + rng() % 3000000;
        Piece piece{0, size, uint8_t(rng())};
        fill(arena.Grow(size, &piece.at), size, piece.seed);
        pieces.push_back(piece);
      }
      if (rewind) {
        arena.Rewind(mark);
        pieces.resize(kept);
      }
    }
    size_t total = 0;
    for (const Piece& piece : pieces) {
      intact = intact && holds(arena.At(piece.at), piece.size, piece.seed);
      total += piece.size;
    }
    apart = apart && arena.size() == total;
    arena.Recycle();
  }
  CHECK(intact);
  CHECK(apart);
}

uint32_t SwitchSetting(const std::string& name) {
  std::ifstream in(std::filesystem::path(__FILE__).parent_path().parent_path() / "gtav_switch.toml");
  const std::string prefix = name + " = ";
  for (std::string line; std::getline(in, line);)
    if (line.rfind(prefix, 0) == 0) return uint32_t(std::stoul(line.substr(prefix.size())));
  CHECK(!"the setting is in gtav_switch.toml");
  return 0;
}

void test_switch_sound_and_read_caches_keep_to_their_share_of_the_heap() {
  constexpr uint32_t kShareMb = 224;
  CHECK(SwitchSetting("xma_frame_cache_mb") + SwitchSetting("masseffect_io_ranges_mb") <= kShareMb);
}

void test_out_of_memory_handler_counts_a_call_that_freed_nothing() {
  gtav::native::InstallOutOfMemoryHandler();
  const std::new_handler handler = std::set_new_handler(nullptr);
  gtav::native::TakeOutOfMemoryStats();
  bool threw = false;
  try {
    handler();
  } catch (const std::bad_alloc&) {
    threw = true;
  }
  const gtav::native::OutOfMemoryStats stats = gtav::native::TakeOutOfMemoryStats();
  CHECK(threw);
  CHECK(stats.calls == 1 && stats.freed == 0 && stats.empty == 1);
}

void test_xma_cache_trim_survives_a_refused_allocation() {
  rex::audio::XmaFrameCache cache;
  constexpr uint32_t kFrames = 2000;
  for (uint32_t id = 0; id < kFrames; ++id) AddXmaFrame(cache, id);
  CHECK(cache.live == kFrames);
  const size_t before = cache.bytes;
  size_t freed = 0;
  bool threw = false;
  t_new_budget = 0;
  try {
    freed = cache.Trim(before / 2);
  } catch (const std::bad_alloc&) {
    threw = true;
  }
  t_new_budget = -1;
  CHECK(!threw);
  CHECK(freed >= before / 2 && cache.bytes == before - freed);
  CHECK(cache.Trim(~size_t(0)) == before - freed);
  CHECK(cache.live == 0 && cache.bytes == 0);
  for (uint32_t id = 0; id < kFrames; ++id) CHECK(!FindXmaFrame(cache, id));
}

void test_xma_cache_add_survives_a_refused_allocation() {
  rex::audio::XmaFrameCache cache;
  uint32_t cached = 0;
  for (uint32_t id = 0; id < 600; ++id) {
    bool threw = false;
    t_new_budget = long(id % 6);
    try {
      AddXmaFrame(cache, id);
    } catch (const std::bad_alloc&) {
      threw = true;
    }
    t_new_budget = -1;
    CHECK(!threw);
    cached += FindXmaFrame(cache, id) != nullptr;
    CHECK(cache.live == cached);
    CHECK(cache.refused == id + 1 - cached);
  }
  CHECK(cached >= 100 && cached < 600);
  const size_t before = cache.bytes;
  CHECK(cache.Trim(~size_t(0)) == before);
  CHECK(cache.live == 0 && cache.bytes == 0);
}

double XmaAddAndTrimMs(rex::audio::XmaFrameCache& cache, uint32_t first_id) {
  const auto start = std::chrono::steady_clock::now();
  for (uint32_t i = 0; i < 20000; ++i) {
    AddXmaFrame(cache, first_id + i);
    CHECK(cache.Trim(1) > 0);
  }
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

void test_xma_cache_trims_an_emptied_cache_as_fast_as_a_new_one() {
  rex::audio::XmaFrameCache fresh, emptied;
  constexpr uint32_t kFrames = 200000;
  for (uint32_t id = 0; id < kFrames; ++id) AddXmaFrame(emptied, id);
  emptied.Trim(~size_t(0));
  CHECK(emptied.live == 0);
  const double fresh_ms = XmaAddAndTrimMs(fresh, 0);
  const double emptied_ms = XmaAddAndTrimMs(emptied, kFrames);
  CHECK(emptied_ms < 20.0 * fresh_ms + 50.0);
}

using RegShadow = std::array<uint8_t, gtav::native::kRegShadowSize>;

RegShadow MaskedShadow(uint32_t msaa, uint32_t mask) {
  RegShadow shadow{};
  gtav::native::xenos_regs::Write(shadow.data(), 0x2000, msaa << 16);
  gtav::native::xenos_regs::Write(shadow.data(), 0x2312, mask);
  return shadow;
}

void test_sample_mask_tells_draws_apart() {
  namespace regs = gtav::native::xenos_regs;
  CHECK(!regs::SameRendererReads(MaskedShadow(1, 0xFFFF).data(), MaskedShadow(1, 0xF00F).data()));
}

void test_full_sample_mask_needs_no_discard() {
  namespace regs = gtav::native::xenos_regs;
  CHECK(regs::SampleMaskWord(MaskedShadow(0, 0x1111).data()) == 0);
  CHECK(regs::SampleMaskWord(MaskedShadow(1, 0x3333).data()) == 0);
  CHECK(regs::SampleMaskWord(MaskedShadow(1, 0xFFFF).data()) == 0);
  CHECK(regs::SampleMaskWord(MaskedShadow(2, 0xFFFF).data()) == 0);
  CHECK(regs::SampleMaskWord(MaskedShadow(2, 0x3333).data()) != 0);
}

void test_partial_sample_mask_keeps_live_bits_and_sample_count() {
  namespace regs = gtav::native::xenos_regs;
  const uint32_t two = regs::SampleMaskWord(MaskedShadow(1, 0xF0EF).data());
  CHECK((two & 0xFFFF) == 0x3023 && ((two >> 16) & 3) == 1);
  const uint32_t one = regs::SampleMaskWord(MaskedShadow(0, 0xFFEF).data());
  CHECK((one & 0xFFFF) == 0x1101 && ((one >> 16) & 3) == 0);
  const uint32_t four = regs::SampleMaskWord(MaskedShadow(2, 0xFFEF).data());
  CHECK((four & 0xFFFF) == 0xFFEF && ((four >> 16) & 3) == 2);
}

void test_empty_sample_mask_draws_nothing() {
  namespace regs = gtav::native::xenos_regs;
  CHECK(regs::SampleMaskEmpty(regs::SampleMaskWord(MaskedShadow(1, 0x000C).data())));
  CHECK(regs::SampleMaskEmpty(regs::SampleMaskWord(MaskedShadow(0, 0x000E).data())));
  CHECK(!regs::SampleMaskEmpty(regs::SampleMaskWord(MaskedShadow(1, 0x000E).data())));
  CHECK(!regs::SampleMaskEmpty(regs::SampleMaskWord(MaskedShadow(1, 0xFFFF).data())));
}

int main() {
  test_strip_xmem_chunks();
  test_read_rpf_plain();
  test_find_nested_entry();
  test_for_each_rpf_file();
  test_find_shader_containers();
  test_relocate_entry();
  test_patch_pause_menu();
  test_patch_pause_menu_online_tabs();
  test_patch_pause_menu_needs_each_anchor_once();
  test_patch_pause_menu_gyro_rows();
  test_gyro_rows();
  test_rows_round_trip();
  test_rows_nearest_step();
  test_population_steps();
  test_changed_row();
  test_look_presets();
  test_pause_menu_archive();
  test_apply_patches();
  test_extend_read();
  test_patched_size();
  test_switch_buttons_texts();
  test_switch_buttons_faces();
  test_switch_buttons_plus_minus();
  test_switch_buttons_needs_exports();
  test_language_codes();
  test_profile_language();
  test_gamer_name();
  test_xma_loop_fields();
  test_fold_drops_bad_channels();
  test_vmx_madd_rounds_once();
  test_timer_skips_missed_intervals();
  test_clock_cuts_a_nap();
  test_save_set_aside_until_closed();
  test_range_cache_keeps_devices_apart();
  test_package_device_writes_no_index();
  test_packed_mips_sit_on_4k_levels();
  test_packed_base_keeps_its_mips_at_the_base();
  test_range_cache_gives_memory_back();
  test_xma_cache_evicts_the_oldest_frame_not_asked_for();
  test_xma_cache_trim_survives_a_refused_allocation();
  test_xma_cache_add_survives_a_refused_allocation();
  test_xma_cache_trims_an_emptied_cache_as_fast_as_a_new_one();
  test_out_of_memory_handler_counts_a_call_that_freed_nothing();
  test_switch_sound_and_read_caches_keep_to_their_share_of_the_heap();
  test_frame_arena_keeps_pieces_in_place_while_it_grows();
  test_frame_arena_asks_the_allocator_for_one_megabyte_at_a_time();
  test_frame_arena_gives_a_large_piece_one_run_of_bytes();
  test_frame_arena_recycle_keeps_its_blocks_for_the_next_frame();
  test_frame_arena_gives_memory_back_without_asking_for_any();
  test_frame_arena_rewind_takes_back_the_pieces_after_a_mark();
  test_frame_arena_keeps_its_pieces_when_a_block_is_refused();
  test_frame_arena_does_not_ask_again_for_what_was_refused();
  test_frame_arena_keeps_every_piece_through_random_frames();
  test_sample_mask_tells_draws_apart();
  test_full_sample_mask_needs_no_discard();
  test_partial_sample_mask_keeps_live_bits_and_sample_count();
  test_empty_sample_mask_draws_nothing();
  test_guest_texel_copy_leaves_the_rest_of_the_block_alone();
  std::puts("ok");
  return 0;
}
