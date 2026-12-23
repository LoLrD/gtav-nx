#pragma once

#include <cstdint>

namespace banjo::hot {

class Shadow {
 public:
  explicit Shadow(uint8_t* live);
  ~Shadow();
  Shadow(const Shadow&) = delete;
  Shadow& operator=(const Shadow&) = delete;

  static bool Supported();
  static bool Holds(const uint8_t* base);

  uint8_t* base() const;
  bool whole() const;
  void Reset();

 private:
  int slot_ = -1;
};

}  // namespace banjo::hot
