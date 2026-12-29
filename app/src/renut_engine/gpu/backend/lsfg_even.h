#pragma once

#include <algorithm>
#include <cstdint>

#include "renut_engine/gpu/backend/lsfg_pace.h"

namespace renut::gpu::lsfg_even {

inline constexpr int kRefreshes = 2;
inline constexpr double kSlotNs = kRefreshes * lsfg_pace::kRefreshNs;
inline constexpr uint32_t kPictures = 2;

struct Plan : lsfg_pace::Plan {
  bool rest = true;
};

class Pacer {
 public:
  void Reset() { *this = Pacer{}; }
  double IntervalNs() const { return average_ns_; }

  Plan Next(double interval_ns, double waited_ns, double generator_ns, bool ready) {
    const double own = std::clamp(interval_ns - std::max(0.0, waited_ns), kSlotNs, 250e6);
    average_ns_ = average_ns_ > 0 ? average_ns_ * 0.8 + std::clamp(own, average_ns_ * 0.5, average_ns_ * 2.0) * 0.2 : own;
    pace_ns_ = pace_ns_ * 0.8 + std::min(own, kSpike * kSlotNs) * 0.2;
    late_ = own > kLate * kSlotNs ? std::min(late_ + 3, kLateEnough + 3) : std::max(late_ - 1, 0);
    slow_ = pace_ns_ > kSlow * kSlotNs ? slow_ + 1 : 0;
    const bool behind = late_ >= kLateEnough;
    if (!awake_) {
      ++rested_;
      if (!behind && slow_ < kSlowEnough) return {};
      hold_ = rested_ < kLongRest ? std::min(hold_ * 2, kLongestHold) : kHold;
      left_ = hold_;
      awake_ = true;
      carry_ = 0;
    }
    const bool holds_alone = !behind && pace_ns_ - std::max(0.0, generator_ns) <= kAlone * kSlotNs;
    left_ = holds_alone ? left_ - 1 : std::min(left_ + kFrameBack, hold_);
    if (left_ <= 0) {
      const int hold = hold_;
      Reset();
      hold_ = hold;
      rested_ = 0;
      return {};
    }
    Plan plan;
    plan.rest = false;
    plan.step_ns = kSlotNs;
    if (!ready) {
      carry_ = 0;
      return plan;
    }
    Lay(plan);
    return plan;
  }

 private:
  static constexpr double kLate = 1.06, kSpike = 1.25, kSlow = 1.05, kAlone = 1.02, kNear = 0.17, kLongest = 2.3;
  static constexpr int kLateEnough = 8, kSlowEnough = 10, kHold = 30, kLongestHold = 240, kFrameBack = 2;
  static constexpr uint32_t kLongRest = 120;

  void Lay(Plan &plan) {
    const double span = average_ns_ / kSlotNs, most = double(kPictures + 1), unit = span > kLongest ? span / (span < most ? most - 1 : most) : 1.0;
    if (unit > 1.0) {
      carry_ = 0;
      plan.step_ns = unit * kSlotNs;
    }
    double at = unit - carry_;
    plan.real = false;
    for (uint32_t images = 0; at <= span + 1e-6 && images <= kPictures; ++images, at += unit) {
      const bool last = at + unit > span + 1e-6 || images == kPictures;
      if (last && (span - at < kNear || images == kPictures))
        plan.real = true;
      else
        plan.time[plan.generated++] = float(std::clamp(at / span, 0.02, 0.98));
    }
    carry_ = std::clamp(span - (at - unit), 0.0, 0.999);
  }

  double average_ns_ = 0, pace_ns_ = kSlotNs, carry_ = 0;
  int late_ = 0, slow_ = 0, hold_ = kHold, left_ = 0;
  uint32_t rested_ = kLongRest;
  bool awake_ = false;
};

class Backlog {
 public:
  void Reset() { *this = Backlog{}; }

  double Due(double now_ns) const { return std::max(now_ns, due_ns_ + interval_ * lsfg_pace::kRefreshNs); }

  int Interval(double now_ns, bool rest) const {
    return rest && interval_ == kRefreshes && since_ >= kApart && Due(now_ns) - now_ns > 0.75 * lsfg_pace::kRefreshNs ? 1 : kRefreshes;
  }

  void Show(double now_ns, int interval) {
    due_ns_ = Due(now_ns);
    interval_ = interval;
    since_ = interval == 1 ? 1 : since_ + 1;
  }

 private:
  static constexpr uint32_t kApart = 6;
  double due_ns_ = 0;
  int interval_ = kRefreshes;
  uint32_t since_ = kApart;
};

struct Held {
  int most_fps = 0;
  uint32_t refreshes = 0;
};

inline Held HeldBy(int cap, int hold) {
  const bool holds = hold > 0 && (cap <= 0 || cap >= hold);
  return {holds ? hold : cap, holds && 60 % hold == 0 ? uint32_t(60 / hold) : 0u};
}

}  // namespace renut::gpu::lsfg_even
