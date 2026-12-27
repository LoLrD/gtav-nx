#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace gtav::units {

constexpr uint32_t kEnglish = 0, kRussian = 7, kKorean = 8, kJapanese = 10, kLanguages = 12;
constexpr double kKilometersInMile = 1.609344;

constexpr uint32_t Joaat(std::string_view text) {
  uint32_t h = 0;
  for (char c : text) {
    h += uint8_t(c >= 'A' && c <= 'Z' ? c + 32 : c);
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

struct Swap {
  std::string_view from, to;
};

constexpr std::array<Swap, kLanguages> kJumpSwaps = {{{"~ft", "~m"},
                                                       {"mètre(s)", "pied(s)"},
                                                       {"~ m", "~ ft"},
                                                       {"~m", "~ft"},
                                                       {"metros", "pies"},
                                                       {"metros", "pés"},
                                                       {"~m", "~ft"},
                                                       {"~ м", "~ фт"},
                                                       {"미터", "피트"},
                                                       {"公尺", "呎"},
                                                       {},
                                                       {"~m", "~ft"}}};

constexpr std::array<std::array<Swap, 3>, kLanguages> kWalkSwaps = {{
    {{{"5 miles", "8 kilometers"}, {"miles", "kilometers"}}},
    {{{"8 kilomètres", "5 miles"}, {"kilomètres", "miles"}}},
    {{{"8 Kilometer", "5 Meilen"}, {"Kilometer", "Meilen"}}},
    {{{"8 km", "5 miglia"}, {"km", "miglia"}}},
    {{{"kilómetros recorridos", "millas recorridas"}, {"kilómetros", "millas"}, {"8 millas", "5 millas"}}},
    {{{"quilômetros caminhados", "milhas caminhadas"}, {"quilômetros", "milhas"}, {"8 milhas", "5 milhas"}}},
    {{{"8 km", "5 mil"}, {"km", "mil"}}},
    {{{"8 километров", "5 миль"}, {"км", "миль"}}},
    {{{"8km를", "5마일을"}, {"8km", "5마일"}, {"km", "마일"}}},
    {{{"8µ公里", "5µ哩"}, {"公里", "哩"}}},
    {},
    {{{"kilómetros recorridos", "millas recorridas"}, {"kilómetros", "millas"}, {"8 millas", "5 millas"}}},
}};

constexpr bool EveryLanguageSwaps() {
  for (uint32_t language = 0; language < kLanguages; ++language) {
    if (language == kJapanese) continue;
    if (kJumpSwaps[language].from.empty() || kJumpSwaps[language].to.empty()) return false;
    if (kWalkSwaps[language][0].from.empty()) return false;
    for (const Swap& swap : kWalkSwaps[language])
      if (swap.from.empty() != swap.to.empty()) return false;
  }
  return true;
}
static_assert(EveryLanguageSwaps());

constexpr uint32_t kJump = Joaat("USJ_STATS");
constexpr std::array<uint32_t, 4> kWalk = {Joaat("EPSDES_01"), Joaat("EPSDES_02"), Joaat("EPSDES_HE"),
                                           Joaat("EPSDES_WIPE")};
constexpr uint32_t kWind = Joaat("AHT_WIND_UPPR");

constexpr std::array<std::string_view, 5> kMilesAnHour = {"mph", "MPH", "миль в час", "мили в час", "миль/ч"};
constexpr std::array<std::string_view, 2> kKilometersAnHour = {"km/h", "км/ч"};
constexpr std::string_view kSpoken = "~z~", kSpaces[] = {" ", "µ", ""};
constexpr std::string_view kToSixty = "0-60", kToHundred = "0-100";

inline bool ReplaceAll(std::string& text, std::string_view from, std::string_view to) {
  bool found = false;
  for (size_t at = 0; !from.empty() && (at = text.find(from, at)) != std::string::npos; at += to.size()) {
    text.replace(at, from.size(), to);
    found = true;
  }
  return found;
}

template <size_t N>
bool HasAny(std::string_view text, const std::array<std::string_view, N>& words) {
  for (std::string_view word : words)
    if (text.find(word) != std::string_view::npos) return true;
  return false;
}

inline bool ReplaceSpeed(std::string& text, std::string_view from, std::string_view to, double scale) {
  bool found = false;
  for (size_t at = 0; (at = text.find(from, at)) != std::string::npos;) {
    size_t end = at;
    for (std::string_view space : kSpaces) {
      if (!std::string_view(text).substr(0, at).ends_with(space)) continue;
      end = at - space.size();
      break;
    }
    size_t start = end;
    while (start && text[start - 1] >= '0' && text[start - 1] <= '9') --start;
    int number = 0;
    if (start == end || std::from_chars(text.data() + start, text.data() + end, number).ec != std::errc()) {
      at += from.size();
      continue;
    }
    const std::string there = std::to_string(std::lround(number * scale)) + " " + std::string(to);
    text.replace(start, at + from.size() - start, there);
    at = start + there.size();
    found = true;
  }
  return found;
}

inline std::optional<std::string> TextInUnits(uint32_t hash, std::string_view text, uint32_t language, bool metric) {
  if (language >= kLanguages) return std::nullopt;
  const std::string_view speed = kKilometersAnHour[language == kRussian];
  const std::string_view miles = language == kRussian ? kMilesAnHour.back() : kMilesAnHour.front();
  const bool walk = std::find(kWalk.begin(), kWalk.end(), hash) != kWalk.end(), written = walk || hash == kJump;
  if (written ? (language == kEnglish) != metric : hash == kWind && !metric) return std::nullopt;
  if (!written && hash != kWind &&
      (language == kKorean || text.starts_with(kSpoken) || HasAny(text, kMilesAnHour) == HasAny(text, kKilometersAnHour)))
    return std::nullopt;

  std::string out(text);
  bool changed = false;
  if (walk) {
    for (const Swap& swap : kWalkSwaps[language]) changed |= ReplaceAll(out, swap.from, swap.to);
  } else if (written) {
    changed = ReplaceAll(out, kJumpSwaps[language].from, kJumpSwaps[language].to);
  } else if (hash == kWind) {
    for (std::string_view word : kMilesAnHour) changed |= ReplaceAll(out, word, speed);
  } else if (metric) {
    for (std::string_view word : kMilesAnHour) changed |= ReplaceSpeed(out, word, speed, kKilometersInMile);
    ReplaceAll(out, kToSixty, kToHundred);
  } else {
    for (std::string_view word : kKilometersAnHour) changed |= ReplaceSpeed(out, word, miles, 1.0 / kKilometersInMile);
    ReplaceAll(out, kToHundred, kToSixty);
  }
  return changed ? std::optional(std::move(out)) : std::nullopt;
}

}  // namespace gtav::units
