#pragma once

#include "net/trouble.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace gtav::online {

constexpr uint32_t kXnaddrBytes = 36, kSessionBytes = 60, kGameFileNumbers = 9;

using Xnaddr = std::array<uint8_t, kXnaddrBytes>;
using SessionInfo = std::array<uint8_t, kSessionBytes>;
using GameFiles = std::array<uint32_t, kGameFileNumbers>;

struct Player {
  uint32_t ip = 0;
  uint64_t xuid = 0;
  std::string name;
  Xnaddr xnaddr{};
  bool hosts = false, direct = true;
  SessionInfo session{};
  GameFiles files{};
  uint64_t clock = 0;
};

enum class Reach { kWaiting, kHeard, kLost };

const Player& Me();
std::vector<Player> Players();
std::optional<Player> PlayerAt(uint32_t ip);
std::optional<Player> RoomHost();
bool KeepsRoom();
Reach PeerReach(uint32_t ip);
bool HostIsQuiet();
bool PeerIsAnotherVersion();
std::string RoomCode();
Trouble WhyNoFriend();
struct Traffic {
  uint64_t came = 0, lost = 0;
  int delay_ms = -1;
};
Traffic TakeTraffic();
void NoteNet(const std::string& line);

void ShareFiles(const GameFiles& files);
void ShareClock(uint64_t now_ms);
std::optional<uint64_t> HostClock();
std::optional<uint64_t> LatestClock();
void StartPeer();
void StopPeer();
std::string InviteFriend();
bool JoinFriend(const std::string& code);
void CloseRoom();
bool FriendHasOtherFiles();
void PollJoin();

void SocketBound(uint16_t port, uint32_t handle);
void SocketClosed(uint32_t handle);
bool SendGame(uint32_t to_ip, uint16_t from_port, uint16_t to_port, const uint8_t* data, uint32_t size);

uint64_t Arrivals();
void WaitArrival(uint64_t seen, std::chrono::steady_clock::time_point until);

}  // namespace gtav::online
