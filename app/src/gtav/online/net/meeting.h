#pragma once

#include "game_packet.h"
#include "room_wire.h"
#include "trouble.h"

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace gtav::online {

class Meeting {
 public:
  using Clock = std::chrono::steady_clock;
  using Place = room_wire::Place;
  using Side = room_wire::Side;
  using Send = std::function<void(const Place&, seal::View)>;

  struct Servers {
    std::vector<std::string> stun, brokers;
    bool on_this_machine = false;
  };

  struct Traffic {
    uint64_t came = 0, lost = 0;
    std::optional<std::chrono::milliseconds> delay;
  };

  Meeting(Side side, const std::string& code, std::vector<Place> home, const Servers& servers, Send send);
  ~Meeting();
  Meeting(const Meeting&) = delete;
  Meeting& operator=(const Meeting&) = delete;

  void Tick();
  void RouterOpened(uint16_t port);
  std::optional<seal::Bytes> Take(const Place& from, seal::View data);
  void Say(seal::View plain);
  bool RoomOpen() const;
  bool FriendHere() const;
  bool Linked() const;
  bool RoomLeft() const;
  Trouble Why() const;
  Traffic TakeTraffic();

 private:
  struct Broker;
  struct Stun {
    std::string name;
    Place place;
    std::array<uint8_t, 12> asked{};
    std::optional<Place> seen;
  };
  struct Friend {
    room_wire::SessionId session{};
    std::vector<Place> places;
    room_wire::Channel* channel = nullptr;
    Clock::time_point met{}, linked_at{}, heard{}, next_knock{}, next_ask{};
    std::optional<std::chrono::duration<double, std::milli>> delay;
    std::optional<Place> best;
  };

  void TickStun(Clock::time_point now);
  bool TakeStun(const Place& from, seal::View data);
  void ChoosePlaces(Clock::time_point now);
  void TickBroker(Broker& broker, Clock::time_point now);
  void Hear(Broker& broker, Clock::time_point now);
  void Post(Broker& broker, Clock::time_point now);
  void Met(const room_wire::Post& post, Clock::time_point now);
  bool Allowed(const Place& place, bool same_home) const;
  void Knock(Clock::time_point now);
  void LeaveRoom();
  void LoseFriend(Clock::time_point now);
  void AskDelay(Clock::time_point now);
  void HearDelay(seal::View stamp, Clock::time_point now);
  void SealAndSend(const Place& to, uint8_t kind, seal::View plain);

  mutable std::mutex mutex_;
  const Side side_;
  const Servers servers_;
  const Send send_;
  const std::vector<Place> home_;
  Clock::time_point started_ = Clock::now();
  const room_wire::Room room_;
  room_wire::SessionId session_{};
  std::vector<Stun> stun_;
  std::vector<std::unique_ptr<Broker>> brokers_;
  std::vector<Place> places_;
  uint64_t places_version_ = 0;
  int stun_rounds_ = 0;
  uint16_t router_port_ = 0;
  Clock::time_point next_stun_{};
  std::map<room_wire::SessionId, room_wire::Channel> channels_;
  struct Counted {
    uint64_t newest = 0, came = 0;
  };
  std::map<room_wire::SessionId, Counted> counted_;
  std::optional<Friend> friend_;
  bool room_left_ = false, no_route_ = false;
  Allowance allowance_{1500, 500};
};

}  // namespace gtav::online
