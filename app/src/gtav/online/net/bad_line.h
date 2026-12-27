#pragma once

#include "room_wire.h"

#include <chrono>
#include <deque>
#include <mutex>
#include <random>

namespace gtav::online {

class BadLine {
 public:
  using Clock = std::chrono::steady_clock;

  template <class Send>
  void Carry(const room_wire::Place& to, seal::View data, int lost_percent, int delay_ms, int jitter_ms, const Send& send) {
    std::lock_guard lock(mutex_);
    if (int(random_() % 100) < lost_percent) return;
    if (delay_ms + jitter_ms <= 0) return send(to, data);
    const auto due = Clock::now() + std::chrono::milliseconds(delay_ms + (jitter_ms ? int(random_() % uint32_t(jitter_ms)) : 0));
    waiting_.push_back({due, to, {data.begin(), data.end()}});
  }

  template <class Send>
  void Deliver(const Send& send) {
    std::lock_guard lock(mutex_);
    const auto now = Clock::now();
    for (auto it = waiting_.begin(); it != waiting_.end();) {
      if (it->due > now) {
        ++it;
        continue;
      }
      send(it->to, it->data);
      it = waiting_.erase(it);
    }
  }

 private:
  struct Letter {
    Clock::time_point due;
    room_wire::Place to;
    seal::Bytes data;
  };

  std::mutex mutex_;
  std::deque<Letter> waiting_;
  std::minstd_rand random_{1};
};

}  // namespace gtav::online
