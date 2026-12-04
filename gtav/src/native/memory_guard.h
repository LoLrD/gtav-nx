#pragma once

#include <cstdint>

namespace gtav::native {

struct OutOfMemoryStats {
  uint64_t calls = 0;
  uint64_t freed = 0;
  uint64_t empty = 0;
};

void InstallOutOfMemoryHandler();
OutOfMemoryStats TakeOutOfMemoryStats();

}  // namespace gtav::native
