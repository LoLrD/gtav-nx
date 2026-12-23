// Port 957 (hydro-thunder-nx): present_cadence_rule.h, street12_present_after_submit.
//  - key off: port 697's targets exactly (start = the release, target half a refresh before the last refresh, the last refresh the deadline);
//  - key on, a cap of two refreshes with an anchor: start = the anchor, the target 1 ms after the second refresh, the third refresh the
//    deadline, and never past the deadline (a refresh of a millisecond or less);
//  - key on with another cap, or without an anchor: port 697's targets.
// Every case is a static_assert, so a syntax-only compile runs them.
//
// Build: clang++ -std=c++20 -O2 -static -I app/src tools/tests/present_cadence_rule_test.cpp -o pc && ./pc
#include "renut_engine/present_cadence_rule.h"

#include <cstdio>

using namespace banjo::display_sync;

constexpr uint64_t P = 16'666'667;       // a refresh at 60 Hz
constexpr uint64_t AT = 5'000'000'000;   // a release
constexpr uint64_t ANCHOR = AT - 2'000'000;  // the release less the display's phase

// port 697, whatever the key says for a cap that is not two refreshes
static_assert(CadenceFor(false, 2, P, AT, ANCHOR).start == AT);
static_assert(CadenceFor(false, 2, P, AT, ANCHOR).deadline == AT + 2 * P);
static_assert(CadenceFor(false, 2, P, AT, ANCHOR).target == AT + 2 * P - P / 2);
static_assert(CadenceFor(false, 4, P, AT, ANCHOR).target == AT + 4 * P - P / 2);
static_assert(CadenceFor(true, 3, P, AT, ANCHOR).start == AT);
static_assert(CadenceFor(true, 3, P, AT, ANCHOR).deadline == AT + 3 * P);
static_assert(CadenceFor(true, 3, P, AT, ANCHOR).target == AT + 3 * P - P / 2);
static_assert(CadenceFor(true, 4, P, AT, ANCHOR).target == AT + 4 * P - P / 2);
// no anchor: nothing to count from
static_assert(CadenceFor(true, 2, P, AT, 0).start == AT);
static_assert(CadenceFor(true, 2, P, AT, 0).target == AT + 2 * P - P / 2);
// the third refresh
static_assert(CadenceFor(true, 2, P, AT, ANCHOR).start == ANCHOR);
static_assert(CadenceFor(true, 2, P, AT, ANCHOR).deadline == ANCHOR + 3 * P);
static_assert(CadenceFor(true, 2, P, AT, ANCHOR).target == ANCHOR + 2 * P + kCadenceQueueSlackNs);
static_assert(CadenceFor(true, 2, P, AT, ANCHOR).target < CadenceFor(true, 2, P, AT, ANCHOR).deadline);
static_assert(CadenceFor(true, 2, P, AT, ANCHOR).target > CadenceFor(true, 2, P, AT, ANCHOR).start + 2 * P);
// a refresh of 1 ms or less: the target is held at the deadline
static_assert(CadenceFor(true, 2, 1'000'000, AT, ANCHOR).target <= CadenceFor(true, 2, 1'000'000, AT, ANCHOR).deadline);
static_assert(CadenceFor(true, 2, 100'000, AT, ANCHOR).target == CadenceFor(true, 2, 100'000, AT, ANCHOR).deadline);
// the target is never after the deadline, whatever the numbers
static_assert([] {
  for (uint64_t refreshes = 2; refreshes <= 6; ++refreshes)
    for (uint64_t period : {100'000ull, 8'333'333ull, 16'666'667ull, 33'333'333ull})
      for (bool after : {false, true}) {
        const auto t = CadenceFor(after, refreshes, period, AT, ANCHOR);
        if (t.target > t.deadline || t.deadline <= t.start)
          return false;
      }
  return true;
}());

constexpr uint64_t MS = 1'000'000;
constexpr uint64_t V = 1'000 * P;
constexpr uint64_t GPU = 21 * MS;
constexpr uint64_t FreeAt(uint64_t shown) { return shown + P + kEvenMarginNs - GPU; }

static_assert(NextRefresh(V, V, P) == V + P);
static_assert(NextRefresh(V + 1, V, P) == V + P);
static_assert(NextRefresh(V + P - 1, V, P) == V + P);
static_assert(NextRefresh(V - 1, V, P) == V);

static_assert(HandOverAt(V + 1 * MS, V, P, 2, GPU, {V - 30 * MS, V, true}) == V + 1 * MS);
static_assert(HandOverAt(V - 6 * MS, V - P, P, 2, GPU, {V - 40 * MS, V - P, true}) == V - 6 * MS);
static_assert(HandOverAt(V - 6 * MS, V - P, P, 2, GPU, {V - 40 * MS, 0, true}) == FreeAt(V));
static_assert(HandOverAt(V - 6 * MS, V - P, P, 2, GPU, {V - 22 * MS, 0, false}) == FreeAt(V));
static_assert(HandOverAt(V + 13 * MS, V, P, 2, GPU, {V - 20 * MS, 0, false}) == FreeAt(V + P));
static_assert(HandOverAt(V - 15 * MS, V - P, P, 2, GPU, {V - 20 * MS, 0, false}) == V - 15 * MS);
static_assert(HandOverAt(V + 1 * MS, V, P, 3, GPU, {V - 40 * MS, V, true}) == FreeAt(V) + P);
static_assert(HandOverAt(V + 500 * MS, V + 499 * MS, P, 2, GPU, {V, V + P, true}) == V + 500 * MS);

static_assert([] {
  constexpr int64_t JITTER[] = {0, 3, -2, 4, -4, 1, 5, -3, 2, -5, 0, 4, -1, 3, -4, 2};
  for (uint64_t phase = 0; phase < P; phase += P / 16) {
    uint64_t handed = 0, shown = 0, worst = 0;
    for (uint64_t n = 1; n <= 400; ++n) {
      const uint64_t ready = V + phase + 2 * n * P + uint64_t(6 + JITTER[n * 7 % 16]) * MS;
      const uint64_t vsync = NextRefresh(ready, V, P) - P;
      const uint64_t at = handed ? HandOverAt(ready, vsync, P, 2, GPU, {handed, shown <= ready ? shown : 0, shown - P <= ready}) : ready;
      const uint64_t next = NextRefresh(at + GPU + MS, V, P);
      if (at < ready || at - ready >= P)
        return false;
      if (n > 40 && next - shown != 2 * P)
        ++worst;
      handed = at;
      shown = next;
    }
    if (worst > 4)
      return false;
  }
  return true;
}());

int main() {
  std::printf("present_cadence_rule_test: OK\n");
  return 0;
}
