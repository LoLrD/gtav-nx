#include <chrono>
#include <cstdint>
#include <cstdio>

#include "../src/system/console_years.h"

namespace {

using namespace std::chrono;
using rex::system::kConsoleYearsBegin;
using rex::system::kConsoleYearsEnd;
using rex::system::kFileTimeDay;
using rex::system::WithinConsoleYears;

int g_failures = 0;

constexpr sys_days kEpoch{1601y / January / 1};

uint64_t FileTime(year_month_day day, uint64_t rest) {
  return static_cast<uint64_t>((sys_days{day} - kEpoch).count()) * kFileTimeDay + rest;
}

void Check(bool ok, int line) {
  if (!ok) {
    std::printf("FAIL line %d\n", line);
    ++g_failures;
  }
}

#define CHECK(ok) Check((ok), __LINE__)

}  // namespace

int main() {
  constexpr uint64_t noon = kFileTimeDay / 2 + 1234567;
  CHECK(WithinConsoleYears(FileTime(2026y / December / 23, noon)) == FileTime(2026y / December / 23, noon));
  CHECK(WithinConsoleYears(FileTime(2053y / December / 10, noon)) == FileTime(2025y / December / 10, noon));
  CHECK(WithinConsoleYears(FileTime(2029y / July / 25, noon)) == FileTime(2025y / July / 25, noon));
  CHECK(WithinConsoleYears(FileTime(2031y / January / 1, noon)) == FileTime(2027y / January / 1, noon));
  CHECK(WithinConsoleYears(FileTime(2032y / February / 29, noon)) == FileTime(2028y / February / 29, noon));
  CHECK(WithinConsoleYears(FileTime(1970y / January / 1, 0)) == FileTime(2010y / January / 1, 0));
  CHECK(WithinConsoleYears(FileTime(2000y / January / 1, noon)) == FileTime(2012y / January / 1, noon));
  CHECK(WithinConsoleYears(kConsoleYearsBegin) == kConsoleYearsBegin);
  CHECK(WithinConsoleYears(kConsoleYearsEnd - 1) == kConsoleYearsEnd - 1);
  for (sys_days day{1970y / January / 1}; day < sys_days{2099y / December / 31}; day += days{1}) {
    const uint64_t host = static_cast<uint64_t>((day - kEpoch).count()) * kFileTimeDay + noon;
    const uint64_t guest = WithinConsoleYears(host);
    const year_month_day want{day};
    const year_month_day got{kEpoch + days{static_cast<int64_t>(guest / kFileTimeDay)}};
    CHECK(guest >= kConsoleYearsBegin && guest < kConsoleYearsEnd);
    CHECK(guest % kFileTimeDay == noon);
    CHECK(got.month() == want.month() && got.day() == want.day());
    CHECK(rex::system::YearOfFileTime(host) == static_cast<int>(want.year()));
  }
  std::printf("%s (%d failures)\n", g_failures ? "FAILED" : "ok", g_failures);
  return g_failures ? 1 : 0;
}
