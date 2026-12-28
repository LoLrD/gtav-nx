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
  using Member = room_wire::SessionId;
  using Send = std::function<void(const Place&, seal::View)>;

  struct Servers {
    std::vector<std::string> stun, brokers;
    bool on_this_machine = false;
  };

  struct Word {
    Member from{};
    seal::Bytes data;
  };

  struct Traffic {
    uint64_t came = 0, lost = 0;
    std::optional<std::chrono::milliseconds> delay;
  };

  static constexpr size_t kMostTogether = 4;

  Meeting(Side side, const std::string& code, std::vector<Place> home, const Servers& servers, Send send);
  ~Meeting();
  Meeting(const Meeting&) = delete;
  Meeting& operator=(const Meeting&) = delete;

  void Tick();
  bool NeedsRouter() const;
  void RouterOpened(uint16_t port);
  void TakeTheRoom();
  std::optional<Word> Take(const Place& from, seal::View data);
  void Say(const Member& to, seal::View plain);
  void SayToAll(seal::View plain);
  const Member& Me() const { return me_; }
  std::vector<Member> Friends() const;
  std::optional<Member> RoomHost() const;
  bool Hosting() const;
  bool Direct(const Member& member) const;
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
    std::vector<Place> places, all_places;
    room_wire::Channel* channel = nullptr;
    Clock::time_point met{}, linked_at{}, heard{}, next_knock{}, next_ask{}, next_list{};
    std::optional<std::chrono::duration<double, std::milli>> delay;
    std::optional<Place> best;
    bool through_host = false, no_route = false;

    bool Reached() const { return best || through_host; }
  };
  struct Counted {
    uint64_t newest = 0, came = 0;
  };

  void TickStun(Clock::time_point now);
  bool TakeStun(const Place& from, seal::View data);
  void ChoosePlaces(Clock::time_point now);
  void TickRoom(Clock::time_point now);
  void TickFriends(Clock::time_point now);
  void TickBroker(Broker& broker, Clock::time_point now);
  void Hear(Broker& broker, Clock::time_point now);
  void Post(Broker& broker, Clock::time_point now);
  void Publish(Broker& broker, Side side);
  void Met(const room_wire::Post& post, Clock::time_point now);
  void HearHost(const room_wire::Post& post, Clock::time_point now);
  Friend* Know(const Member& member, const std::vector<Place>& places, bool by_role, Clock::time_point now);
  bool Allowed(const Place& place, bool same_home) const;
  void Knock(const Member& member, Friend& it, Clock::time_point now);
  void Reach(Friend& it, Clock::time_point now);
  void TellMembers(Clock::time_point now);
  void HearMembers(const Member& from, seal::View list, Clock::time_point now);
  void PassOn(const Member& from, seal::View letter);
  std::optional<Word> Read(const Member& from, seal::View plain, bool passed_on, Clock::time_point now);
  void EnterRoom(Clock::time_point now);
  void LeaveRoom();
  void SealAndSend(const Member& to, Friend& it, uint8_t kind, seal::View plain);
  void HearDelay(Friend& it, seal::View stamp, Clock::time_point now);
  bool HostReached() const;
  bool OthersReached(const Member& but) const;
  void KeepRoom(Clock::time_point now);
  bool WantsRoom(Clock::time_point now) const;

  mutable std::mutex mutex_;
  Side side_;
  const Servers servers_;
  const Send send_;
  const std::vector<Place> home_;
  const Clock::time_point born_ = Clock::now();
  Clock::time_point started_ = Clock::now(), host_lost_{};
  const room_wire::Room room_;
  Member me_{};
  std::optional<Member> host_;
  uint8_t term_ = 0;
  bool had_friends_ = false;
  std::vector<Stun> stun_;
  std::vector<std::unique_ptr<Broker>> brokers_;
  std::vector<Place> places_;
  uint64_t places_version_ = 0;
  int stun_rounds_ = 0;
  uint16_t router_port_ = 0;
  Clock::time_point next_stun_{};
  std::map<Member, room_wire::Channel> channels_;
  std::map<Member, Counted> counted_;
  std::map<Member, Friend> friends_;
  bool room_left_ = false;
  Allowance allowance_{1500, 500}, passing_{240, 120};
};

}  // namespace gtav::online
