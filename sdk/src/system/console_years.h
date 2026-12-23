#pragma once

#include <chrono>
#include <cstdint>

namespace rex::system {

inline constexpr uint64_t kFileTimeDay = 864000000000ull;
inline constexpr uint64_t kFileTimeFourYears = 1461 * kFileTimeDay;

constexpr uint64_t FileTimeOfYear(int year) {
  using namespace std::chrono;
  return static_cast<uint64_t>((sys_days{std::chrono::year{year} / January / 1} - sys_days{1601y / January / 1}).count()) *
         kFileTimeDay;
}

constexpr int YearOfFileTime(uint64_t file_time) {
  using namespace std::chrono;
  return static_cast<int>(
      year_month_day{sys_days{1601y / January / 1} + days{static_cast<int64_t>(file_time / kFileTimeDay)}}.year());
}

inline constexpr uint64_t kConsoleYearsBegin = FileTimeOfYear(2010);
inline constexpr uint64_t kConsoleYearsEnd = FileTimeOfYear(2029);

constexpr uint64_t WithinConsoleYears(uint64_t file_time) {
  if (file_time < kConsoleYearsBegin) {
    return file_time + ((kConsoleYearsBegin - file_time - 1) / kFileTimeFourYears + 1) * kFileTimeFourYears;
  }
  if (file_time >= kConsoleYearsEnd) {
    return file_time - ((file_time - kConsoleYearsEnd) / kFileTimeFourYears + 1) * kFileTimeFourYears;
  }
  return file_time;
}

}  // namespace rex::system
