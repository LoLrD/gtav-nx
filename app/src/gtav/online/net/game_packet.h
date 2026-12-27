#pragma once

#include "seal.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

namespace gtav::online {

struct GamePacket {
  static constexpr uint32_t kMark = 0x47545044;
  static constexpr size_t kHeader = 8, kLargest = 1026;
  static constexpr uint16_t kGamePort = 1000;

  uint16_t from = 0, to = 0;
  seal::View data;
};

inline uint16_t BigWord(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

inline uint32_t MarkOf(seal::View in) {
  return in.size() < GamePacket::kHeader ? 0 : uint32_t(BigWord(in.data())) << 16 | BigWord(in.data() + 2);
}

template <class PortOpen>
std::optional<GamePacket> ReadGamePacket(seal::View in, const PortOpen& port_open) {
  if (MarkOf(in) != GamePacket::kMark || in.size() < GamePacket::kHeader + 2 ||
      in.size() > GamePacket::kHeader + GamePacket::kLargest)
    return std::nullopt;
  const GamePacket packet{BigWord(in.data() + 4), BigWord(in.data() + 6), in.subspan(GamePacket::kHeader)};
  if (!port_open(packet.from) || !port_open(packet.to)) return std::nullopt;
  if (packet.to == GamePacket::kGamePort && size_t(BigWord(packet.data.data())) + 2 > packet.data.size())
    return std::nullopt;
  return packet;
}

class Allowance {
 public:
  Allowance(double each_second, double at_once) : each_second_(each_second), at_once_(at_once), left_(at_once) {}

  bool Spend(std::chrono::steady_clock::time_point now) {
    left_ = std::min(at_once_, left_ + std::max(0.0, std::chrono::duration<double>(now - at_).count()) * each_second_);
    at_ = now;
    if (left_ < 1) return false;
    --left_;
    return true;
  }

 private:
  double each_second_, at_once_, left_;
  std::chrono::steady_clock::time_point at_ = std::chrono::steady_clock::now();
};

}  // namespace gtav::online
