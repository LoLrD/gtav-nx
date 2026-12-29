#include "net/gamer_name.h"

#include <cstdio>
#include <random>
#include <string>
#include <string_view>

namespace {

bool Letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool Digit(char c) { return c >= '0' && c <= '9'; }

bool GameTakes(std::string_view name) {
  if (name.empty() || name.size() > 15 || !Letter(name.front()) || name.back() == ' ') return false;
  for (size_t i = 0; i < name.size(); ++i) {
    if (!Letter(name[i]) && !Digit(name[i]) && name[i] != ' ') return false;
    if (name[i] == ' ' && name[i - 1] == ' ') return false;
  }
  return true;
}

int g_failed = 0;

void Expect(std::string_view nickname, std::string_view wanted) {
  const std::string name = gtav::online::GamerName(nickname, 4821);
  if (name == wanted && GameTakes(name)) return;
  std::printf("FAILED \"%.*s\": \"%s\", not \"%.*s\"%s\n", int(nickname.size()), nickname.data(), name.c_str(),
              int(wanted.size()), wanted.data(), GameTakes(name) ? "" : ", and the game does not take it");
  ++g_failed;
}

}  // namespace

int main() {
  Expect("Banjo", "Banjo");
  Expect("quatr3ll", "quatr3ll");
  Expect("Mr Big 2", "Mr Big 2");
  Expect("Сева", "Seva");
  Expect("Адильжан", "Adilzhan");
  Expect("ЩУКА", "ShchUKA");
  Expect("Владислав Петров", "Vladislav Petro");
  Expect("Қазақ Өмір", "Kazak Omir");
  Expect("Їжак Ґава", "Yizhak Gava");
  Expect("José Müller", "Jose Muller");
  Expect("Łukasz", "Lukasz");
  Expect("night_owl-7", "night owl 7");
  Expect("__x__", "x");
  Expect("  two   words  ", "two words");
  Expect("**Invalid**", "Invalid");
  Expect("2pac", "Player 2pac");
  Expect("007", "Player 007");
  Expect("1234567890123", "Player 12345678");
  Expect("マリオ", "Player 4821");
  Expect("小明7", "Player 7");
  Expect("", "Player 4821");
  Expect("\xff\xfe\xd0", "Player 4821");
  Expect("abcdefghijklmn opq", "abcdefghijklmn");
  Expect("abcdefghijklmnopqrst", "abcdefghijklmno");

  std::mt19937 random(7);
  for (int i = 0; i < 200'000; ++i) {
    std::string nickname(random() % 33, 0);
    for (char& c : nickname) c = char(random() % 4 ? random() : " _aZ9-"[random() % 6]);
    const std::string name = gtav::online::GamerName(nickname, random());
    if (GameTakes(name)) continue;
    std::printf("FAILED: a random nickname gave \"%s\"\n", name.c_str());
    ++g_failed;
    break;
  }
  std::puts(g_failed ? "name_test: FAILED" : "name_test: OK");
  return g_failed != 0;
}
