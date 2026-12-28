#include "online_copies.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using gtav::online::BringCharacterBack;
using gtav::online::KeepCharacterCopy;
using gtav::online::ReadWhole;
using gtav::online::SavedFile;

namespace {

int g_failed = 0;

void Check(bool good, const char* what) {
  std::printf("%s %s\n", good ? "ok  " : "FAIL", what);
  g_failed += !good;
}

struct Card {
  fs::path online = fs::temp_directory_path() / ("copies_test_" + std::to_string(std::rand()));
  fs::path character = gtav::online::CharacterFolder(online);

  Card() { fs::create_directories(character); }
  ~Card() { fs::remove_all(online); }

  void Put(const std::string& name, const std::string& text) { std::ofstream(character / name, std::ios::binary) << text; }
  std::string Text(const std::string& name) const {
    const std::vector<char> data = ReadWhole(character / name);
    return {data.begin(), data.end()};
  }
  void Play(const std::string& day) {
    Put("save_default0000.save", "common " + day);
    Put("save_char0001.save", "character " + day);
    Put("server_stats.bin", "stats " + day);
  }
  void Keep(const std::string& day) {
    std::vector<SavedFile> files;
    for (const char* name : {"save_default0000.save", "save_char0001.save", "server_stats.bin"}) files.push_back({name, ReadWhole(character / name)});
    KeepCharacterCopy(online, files, day);
  }
  std::vector<std::string> Copies() const {
    std::vector<std::string> names;
    if (fs::exists(online / "copies"))
      for (const auto& entry : fs::directory_iterator(online / "copies")) names.push_back(entry.path().filename().string());
    std::ranges::sort(names);
    return names;
  }
};

void TestKeep() {
  Card card;
  card.Play("2026-12-01");
  card.Keep("2026-12-01");
  card.Play("later the same day");
  card.Keep("2026-12-01");
  Check(card.Copies() == std::vector<std::string>{"0001 2026-12-01"}, "one copy a day");
  for (const char* day : {"2026-12-02", "2026-12-03", "2026-12-05"}) card.Play(day), card.Keep(day);
  Check(card.Copies() == std::vector<std::string>{"0002 2026-12-02", "0003 2026-12-03", "0004 2026-12-05"}, "the last three days stay");
  card.Keep("2000-01-01");
  Check(card.Copies() == std::vector<std::string>{"0003 2026-12-03", "0004 2026-12-05", "0005 2000-01-01"},
        "a console that lost its clock pushes out the oldest copy, not the newest");
  fs::create_directories(card.online / "copies" / "my own");
  fs::create_directories(card.online / "copies" / "0006 2026-12-06");
  card.Play("2026-12-07");
  card.Keep("2026-12-07");
  Check(card.Copies() == std::vector<std::string>{"0004 2026-12-05", "0005 2000-01-01", "0007 2026-12-07", "my own"},
        "a half written copy goes away, the player's own folder stays");
}

void TestBringBack() {
  Card card;
  Check(!BringCharacterBack(card.online), "a new player: nothing to bring back");
  card.Play("one");
  Check(!BringCharacterBack(card.online), "no copies yet: nothing happens");
  card.Keep("2026-12-01");
  card.Play("two");
  Check(!BringCharacterBack(card.online) && card.Text("save_char0001.save") == "character two", "all files in place: nothing is touched");
  fs::remove(card.character / "save_char0001.save");
  Check(BringCharacterBack(card.online) == "2026-12-01" && card.Text("save_char0001.save") == "character one" &&
            card.Text("save_default0000.save") == "common one" && card.Text("server_stats.bin") == "stats one",
        "the character's file is gone: all three come from the copy");
  card.Play("three");
  card.Put("server_stats.bin", "");
  Check(BringCharacterBack(card.online) == "2026-12-01" && card.Text("save_char0001.save") == "character one", "an empty file is a lost one");
  card.Play("four");
  fs::rename(card.character / "save_char0001.save", card.character / "save_char0001.save.old");
  Check(!BringCharacterBack(card.online) && card.Text("save_char0001.save") == "character four",
        "switched off while the file was being replaced: the version aside is enough");
  fs::remove_all(card.character);
  Check(BringCharacterBack(card.online) == "2026-12-01" && card.Text("server_stats.bin") == "stats one", "the whole folder is gone: it is made again");
}

void TestNewestWhole() {
  Card card;
  card.Play("one");
  card.Keep("2026-12-01");
  card.Play("two");
  card.Keep("2026-12-02");
  fs::remove(card.online / "copies" / "0002 2026-12-02" / "server_stats.bin");
  fs::remove(card.character / "save_char0001.save");
  Check(BringCharacterBack(card.online) == "2026-12-01", "a half written copy is not used, the one before it is");
  card.Put("save_char0001.save", "broken");
  Check(!BringCharacterBack(card.online) && card.Text("save_char0001.save") == "broken", "a broken file that is not empty is left as it is");
}

}  // namespace

int main() {
  TestKeep();
  TestBringBack();
  TestNewestWhole();
  std::printf(g_failed ? "%d FAILED\n" : "all good\n", g_failed);
  return g_failed != 0;
}
