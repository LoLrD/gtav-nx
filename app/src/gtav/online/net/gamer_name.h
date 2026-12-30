#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace gtav::online {

namespace gamer_name {

constexpr size_t kLongest = 15;

constexpr std::string_view kAccented =
    "AAAAAAACEEEEIIIIDNOOOOO OUUUUYTsaaaaaaaceeeeiiiidnooooo ouuuuyty"
    "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkkLlLlLlL"
    "lLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs";
constexpr char32_t kFirstAccented = 0xC0;

constexpr std::array<std::string_view, 32> kRussian = {
    "a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
    "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "shch", "", "y", "", "e", "yu", "ya"};
constexpr char32_t kFirstRussian = 0x430;

constexpr std::pair<char32_t, std::string_view> kOtherCyrillic[] = {
    {0x451, "yo"}, {0x454, "ye"}, {0x456, "i"}, {0x457, "yi"}, {0x458, "j"}, {0x45E, "u"}, {0x491, "g"}, {0x493, "g"},
    {0x49B, "k"},  {0x4A3, "n"},  {0x4AF, "u"}, {0x4B1, "u"},  {0x4BB, "h"}, {0x4D9, "a"}, {0x4E9, "o"}};

constexpr bool Letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
constexpr bool Digit(char c) { return c >= '0' && c <= '9'; }

inline char32_t Next(std::string_view& text) {
  const uint8_t lead = uint8_t(text.front());
  const size_t bytes = lead < 0x80 ? 1 : (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 0;
  if (!bytes || bytes > text.size()) return text.remove_prefix(1), 0;
  char32_t code = bytes == 1 ? lead : lead & (0x7F >> bytes);
  for (size_t i = 1; i < bytes; ++i) {
    const uint8_t next = uint8_t(text[i]);
    if ((next & 0xC0) != 0x80) return text.remove_prefix(i), 0;
    code = code << 6 | (next & 0x3F);
  }
  text.remove_prefix(bytes);
  return code;
}

constexpr char32_t SmallCyrillic(char32_t code) {
  if (code >= 0x400 && code < 0x410) return code + 0x50;
  if (code >= 0x410 && code < 0x430) return code + 0x20;
  return code >= 0x490 && !(code & 1) ? code + 1 : code;
}

inline std::string InLatin(char32_t code) {
  if (code < 0x80) return std::string(1, Letter(char(code)) || Digit(char(code)) ? char(code) : ' ');
  if (code >= kFirstAccented && code < kFirstAccented + kAccented.size()) return std::string(1, kAccented[code - kFirstAccented]);
  if (code < 0x400 || code > 0x4FF) return " ";
  const char32_t small = SmallCyrillic(code);
  std::string latin = " ";
  if (small >= kFirstRussian && small < kFirstRussian + kRussian.size()) latin = kRussian[small - kFirstRussian];
  for (const auto& [letter, written] : kOtherCyrillic)
    if (letter == small) latin = written;
  if (small != code && !latin.empty() && Letter(latin.front())) latin.front() = char(latin.front() - 'a' + 'A');
  return latin;
}

}  // namespace gamer_name

inline std::string GamerName(std::string_view nickname, uint32_t number) {
  std::string name;
  while (!nickname.empty())
    for (const char c : gamer_name::InLatin(gamer_name::Next(nickname)))
      if (c != ' ' || (!name.empty() && name.back() != ' ')) name += c;
  if (name.empty()) name = std::to_string(number % 10'000);
  if (!gamer_name::Letter(name.front())) name = "Player " + name;
  name.resize(std::min(name.size(), gamer_name::kLongest));
  if (name.back() == ' ') name.pop_back();
  return name;
}

}  // namespace gtav::online
