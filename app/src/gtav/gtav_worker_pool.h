#pragma once

#include <cstdint>

namespace gtav {

enum class PoolWait : uint8_t { kScene, kPacket, kTask, kTasks, kKinds };

class MainPoolWait {
 public:
  explicit MainPoolWait(PoolWait kind);
  ~MainPoolWait();
  MainPoolWait(const MainPoolWait&) = delete;
  MainPoolWait& operator=(const MainPoolWait&) = delete;

 private:
  PoolWait kind_;
  int64_t from_ = 0;
};

}  // namespace gtav
