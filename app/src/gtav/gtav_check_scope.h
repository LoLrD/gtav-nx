#pragma once

#include <cstdint>

namespace gtav {

inline thread_local uint32_t t_checks_running = 0;

struct CheckScope {
  CheckScope() { ++t_checks_running; }
  ~CheckScope() { --t_checks_running; }
  CheckScope(const CheckScope&) = delete;
  CheckScope& operator=(const CheckScope&) = delete;
};

}  // namespace gtav
