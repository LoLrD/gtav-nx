// Port 957 (hydro-thunder-nx 92606f50, 2026-12-14; adapted from street12-nx, port 697): when street12_present_two_refreshes holds an image
// back for its refresh, and where. The rules here are pure (tools/tests/present_cadence_rule_test.cpp); display_sync.cpp reads the clock.
//
// Port 697 (the base's form): the image waits until half a refresh before the frame's last refresh (its release plus the cap).
// Port 957 (street12_present_after_submit, a cap of exactly two refreshes: 30 fps at 60 Hz): the GPU often needs more than two refreshes
// from the release, so the frame is submitted at once and only the queueing of the image waits: until 1 ms after the second refresh from the
// frame's display anchor (the release less the phase), for the third. Any other cap keeps port 697's target, held at the queue.
#pragma once

#include <algorithm>
#include <cstdint>

namespace banjo::display_sync {

constexpr uint64_t kCadenceQueueSlackNs = 1'000'000;  // the image is queued this long after the second refresh

struct CadenceTargets {
  uint64_t start = 0;     // the refresh the frame's refreshes are counted from
  uint64_t target = 0;    // the image is queued at this time at the soonest
  uint64_t deadline = 0;  // later than this the image is late (counted)
};

// refreshes >= 2 (the caller returns for less). 'at' is the frame's release, 'anchor' its release less the display's phase (0: none).
constexpr CadenceTargets CadenceFor(bool after_submit, uint64_t refreshes, uint64_t period, uint64_t at, uint64_t anchor) {
  CadenceTargets t;
  const bool third = after_submit && refreshes == 2 && anchor != 0;
  t.start = third ? anchor : at;
  const uint64_t counted = third ? 3 : refreshes;
  t.deadline = t.start + counted * period;
  t.target = third ? std::min(t.start + 2 * period + kCadenceQueueSlackNs, t.deadline) : t.deadline - period / 2;
  return t;
}

constexpr uint64_t kEvenMarginNs = 2'000'000;

struct ImageBefore {
  uint64_t handed = 0;
  uint64_t shown = 0;
  bool done = false;
};

constexpr uint64_t NextRefresh(uint64_t at, uint64_t vsync, uint64_t period) {
  return at < vsync ? vsync : vsync + ((at - vsync) / period + 1) * period;
}

constexpr uint64_t HandOverAt(uint64_t now, uint64_t vsync, uint64_t period, uint64_t refreshes, uint64_t gpu, const ImageBefore &before) {
  const uint64_t shown = before.shown ? before.shown
                                      : NextRefresh(before.done ? now : std::max(now, before.handed + gpu), vsync, period);
  const uint64_t finish = shown + (refreshes - 1) * period + kEvenMarginNs;
  return finish > now + gpu && finish - now - gpu < period ? finish - gpu : now;
}

}  // namespace banjo::display_sync
