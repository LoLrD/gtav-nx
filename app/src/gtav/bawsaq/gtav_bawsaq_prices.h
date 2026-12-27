#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace gtav::bawsaq {

constexpr uint32_t kCompanies = 39;
constexpr double kCheapest = 15.0, kDearest = 290.0;
constexpr double kFloor = 3.5, kCeiling = 1000.0;
constexpr double kStepMinutes = 15.0, kStep = 0.05;
constexpr uint32_t kWaves = 15;

constexpr uint64_t Mix(uint64_t value) {
  value += 0x9E3779B97F4A7C15ull;
  value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9ull;
  value = (value ^ (value >> 27)) * 0x94D049BB133111EBull;
  return value ^ (value >> 31);
}

constexpr double Chance(uint64_t company, uint64_t wave, int64_t at) {
  return double(Mix(Mix(Mix(company) + wave) + uint64_t(at)) >> 11) * 0x1p-53;
}

constexpr double StartingPrice(uint32_t company) {
  return kCheapest + (kDearest - kCheapest) * Chance(company, kWaves, 0);
}

inline int64_t GameMinutes(int year, uint32_t month, uint32_t day, uint32_t hour, uint32_t minute) {
  using namespace std::chrono;
  const sys_days date = std::chrono::year{year} / month / day;
  return int64_t(date.time_since_epoch().count()) * 1440 + hour * 60 + minute;
}

inline double PriceAt(uint32_t company, int64_t minutes) {
  double price = StartingPrice(company), size = kStep, period = kStepMinutes;
  for (uint32_t wave = 0; wave < kWaves; ++wave) {
    const double at = double(minutes) / period + Chance(company, wave, INT64_MIN), whole = std::floor(at);
    const double from = Chance(company, wave, int64_t(whole)), to = Chance(company, wave, int64_t(whole) + 1);
    price += size * (2.0 * (from + (to - from) * (at - whole)) - 1.0);
    size *= std::numbers::sqrt2;
    period *= 2.0;
  }
  if (price < kFloor) price = kFloor + (kFloor - price) * 0.5;
  return std::min(price, kCeiling);
}

}  // namespace gtav::bawsaq
