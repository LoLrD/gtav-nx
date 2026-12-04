#include "memory_guard.h"

#include <rex/audio/xma/context.h>
#include <rex/filesystem/devices/host_path_file.h>
#include <rex/logging.h>

#include <atomic>
#include <new>

namespace gtav::native {
namespace {

constexpr uint64_t kTrimBytes = 64ull << 20;
std::atomic<uint64_t> g_calls{0};
std::atomic<uint64_t> g_freed{0};

void OnOutOfMemory() {
  thread_local bool inside = false;
  if (inside) throw std::bad_alloc();
  inside = true;
  uint64_t freed = rex::audio::TrimXmaFrameCache(kTrimBytes);
  freed += rex::filesystem::TrimRangeCache(kTrimBytes);
  g_calls.fetch_add(1, std::memory_order_relaxed);
  g_freed.fetch_add(freed, std::memory_order_relaxed);
  if (!freed) {
    try {
      REXLOG_ERROR("[native] out of memory: the sound and read caches had nothing left to give back");
    } catch (...) {
    }
    inside = false;
    throw std::bad_alloc();
  }
  inside = false;
}

}  // namespace

void InstallOutOfMemoryHandler() { std::set_new_handler(OnOutOfMemory); }

OutOfMemoryStats TakeOutOfMemoryStats() { return {g_calls.exchange(0), g_freed.exchange(0)}; }

}  // namespace gtav::native
