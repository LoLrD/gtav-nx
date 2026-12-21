#pragma once

#include <algorithm>
#include <cstdint>

namespace gtav::adaptive {

inline constexpr int kMaxLevel = 3;

// Picks how much optional work to leave out from the game's frame times alone. At the frame cap the time left in a
// frame is not visible in its length, so the way back up is a trial: one level after a calm wait, and a trial that
// fails soon doubles the wait before the next one.
class Rule {
 public:
  // One game frame of `ms`; returns the level (0: everything as configured, up to max_level).
  int Frame(double ms, double target_ms, int max_level) {
    max_level = std::clamp(max_level, 0, kMaxLevel);
    if (max_level == 0) {
      *this = Rule{};
      return 0;
    }
    level_ = std::min(level_, max_level);
    if (!(ms > 0.0)) return level_;
    // A pause, a load or a stall says nothing about the scene's cost.
    if (ms > kStallMs) {
      ClearWindow();
      calm_ms_ = 0.0;
      return level_;
    }
    since_change_ms_ += ms;
    Push(ms, target_ms);
    if (count_ < kWindow) return level_;

    const double mean = sum_ / kWindow;
    const bool heavy = mean > target_ms * kHeavyMean && slow_ >= kHeavyFrames;
    if (heavy) {
      calm_ms_ = 0.0;
      if (level_ < max_level && since_change_ms_ >= kSettleMs) {
        if (recovered_ && since_change_ms_ < kFailedTrialMs) wait_ms_ = std::min(wait_ms_ * 2.0, kLongestWaitMs);
        recovered_ = false;
        Change(std::min(level_ + (mean > target_ms * kVeryHeavyMean ? 2 : 1), max_level));
      }
      return level_;
    }
    calm_ms_ = mean <= target_ms * kCalmMean ? calm_ms_ + ms : 0.0;
    if (recovered_ && since_change_ms_ >= kFailedTrialMs) {
      recovered_ = false;
      wait_ms_ = kFirstWaitMs;
    }
    if (level_ > 0 && calm_ms_ >= wait_ms_) {
      recovered_ = true;
      Change(level_ - 1);
    }
    return level_;
  }

  int level() const { return level_; }
  double wait_ms() const { return wait_ms_; }

  static constexpr int kWindow = 15;
  static constexpr int kHeavyFrames = 4;
  static constexpr double kHeavyMean = 1.08;
  static constexpr double kVeryHeavyMean = 1.4;
  static constexpr double kCalmMean = 1.03;
  static constexpr double kSlowFrame = 1.05;
  static constexpr double kStallMs = 250.0;
  static constexpr double kSettleMs = 1000.0;
  static constexpr double kFirstWaitMs = 5000.0;
  static constexpr double kLongestWaitMs = 40000.0;
  static constexpr double kFailedTrialMs = 10000.0;

 private:
  void Push(double ms, double target_ms) {
    const bool slow = ms > target_ms * kSlowFrame;
    if (count_ == kWindow) {
      sum_ -= times_[at_];
      slow_ -= slows_[at_];
    } else {
      ++count_;
    }
    times_[at_] = ms;
    slows_[at_] = slow;
    sum_ += ms;
    slow_ += slow;
    at_ = (at_ + 1) % kWindow;
  }

  void ClearWindow() { at_ = count_ = slow_ = 0, sum_ = 0.0; }

  void Change(int level) {
    level_ = level;
    since_change_ms_ = calm_ms_ = 0.0;
    ClearWindow();
  }

  double times_[kWindow] = {};
  bool slows_[kWindow] = {};
  int at_ = 0, count_ = 0, slow_ = 0, level_ = 0;
  double sum_ = 0.0, calm_ms_ = 0.0, wait_ms_ = kFirstWaitMs, since_change_ms_ = kSettleMs;
  bool recovered_ = false;
};

// What each level leaves of the configured value. A setting the player keeps at the Xbox 360's own value is never
// lowered: the levels only go further with what the port already reduces.
inline int32_t Every(int32_t configured, int level) {
  constexpr int32_t kMore[kMaxLevel + 1] = {0, 1, 2, 2};
  return configured > 1 ? configured + kMore[level] : configured;
}

inline int32_t Density(int32_t percent, int level) {
  constexpr int32_t kShare[kMaxLevel + 1] = {100, 100, 80, 60};
  return percent < 100 ? std::max(10, percent * kShare[level] / 100) : percent;
}

inline int32_t PedUpdates(int32_t limit, int level) {
  constexpr int32_t kShare[kMaxLevel + 1] = {100, 75, 50, 50};
  return limit > 0 ? std::min(limit, std::max(4, limit * kShare[level] / 100)) : limit;
}

inline int32_t VehicleBudget(int32_t percent, int level) {
  constexpr int32_t kShare[kMaxLevel + 1] = {100, 85, 70, 60};
  return percent < 100 ? std::min(percent, std::max(30, percent * kShare[level] / 100)) : percent;
}

inline float DistanceTarget(int level) {
  constexpr float kFactor[kMaxLevel + 1] = {1.0f, 0.95f, 0.88f, 0.8f};
  return kFactor[level];
}

// The draw distance moves a little each frame, so objects do not disappear all at once at a change of level.
inline float StepDistance(float now, int level) {
  constexpr float kStep = 0.004f;
  const float target = DistanceTarget(level);
  return now < target ? std::min(now + kStep, target) : std::max(now - kStep, target);
}

}  // namespace gtav::adaptive
