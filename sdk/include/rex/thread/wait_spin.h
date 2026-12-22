#pragma once

#include <cstdint>

namespace rex::thread {

enum class WaitSpinRole : uint8_t { kNone, kMain, kWorker };

enum WaitSpinCounter : unsigned {
  kSpinMainSpun = 96,
  kSpinMainSeen,
  kSpinMainNs,
  kSpinWorkerSpun,
  kSpinWorkerSeen,
  kSpinWorkerNs,
  kSpinCounterEnd,
};

void SetWaitSpinRole(WaitSpinRole role);
uint64_t WaitSpinCount(unsigned id);

}  // namespace rex::thread
