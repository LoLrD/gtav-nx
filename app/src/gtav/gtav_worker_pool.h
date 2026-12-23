#pragma once

#include <cstdint>

namespace gtav {

enum class PoolWait : uint8_t { kScene, kPacket, kTask, kTasks, kKinds };

class MainPoolWait {
 public:
  explicit MainPoolWait(PoolWait kind, uint32_t counter = 0);
  ~MainPoolWait();
  MainPoolWait(const MainPoolWait&) = delete;
  MainPoolWait& operator=(const MainPoolWait&) = delete;

 private:
  PoolWait kind_;
  uint32_t counter_;
  int64_t from_ = 0;
};

void InstallPoseWaits();
void MainThreadWaits();

}  // namespace gtav
