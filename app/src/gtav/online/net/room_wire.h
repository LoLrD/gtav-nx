#pragma once

#include "seal.h"

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace gtav::online::room_wire {

struct Place {
  uint32_t ip = 0;
  uint16_t port = 0;
  auto operator<=>(const Place&) const = default;
};

enum class Side : uint8_t { kHost = 1, kGuest = 2 };

using SessionId = std::array<uint8_t, 16>;

constexpr size_t kMostPlaces = 4;

struct Post {
  Side side = Side::kHost;
  SessionId session{};
  std::vector<Place> places;
};

struct Room {
  std::string topic;
  seal::Key key{};
};

Room Enter(std::string_view code);
std::string TopicOf(const Room& room, Side side);
seal::Bytes ClosePost(const Room& room, const Post& post);
std::optional<Post> OpenPost(const Room& room, Side side, seal::View data);

class Channel {
 public:
  Channel(const Room& room, Side mine, const SessionId& host, const SessionId& guest);

  seal::Bytes Close(seal::View plain);
  std::optional<seal::Bytes> Open(seal::View data);
  uint64_t Newest() const { return newest_; }
  uint64_t Came() const { return came_; }

 private:
  static constexpr uint64_t kWindow = 256;

  bool Seen(uint64_t number) const;
  void Note(uint64_t number);

  seal::Key out_{}, in_{};
  uint64_t sent_ = 0, newest_ = 0, came_ = 0;
  std::array<uint64_t, kWindow / 64> seen_{};
};

}  // namespace gtav::online::room_wire
