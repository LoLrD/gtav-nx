#include "online_peer.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/online_play.h>
#include <rex/system/xmemory.h>
#include <rex/system/xsocket.h>
#include <rex/thread.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <thread>

REXCVAR_DEFINE_INT32(gtav_peer_port, 0, "GTAV",
                     "GTA Online with a second copy on this machine: this copy's UDP port on 127.0.0.1; 0 = alone");
REXCVAR_DEFINE_INT32(gtav_peer_to, 0, "GTAV",
                     "GTA Online with a second copy on this machine: the other copy's UDP port on 127.0.0.1");
REXCVAR_DEFINE_BOOL(gtav_peer_join, false, "GTAV",
                    "Join the other copy's session as if its invitation had been accepted, then the setting goes back "
                    "to false");
REXCVAR_DEFINE_STRING(gtav_online_name, "", "GTAV", "The player's name in GTA Online; empty = the profile's name");

namespace {

using namespace gtav::online;
using Clock = std::chrono::steady_clock;
using rex::memory::load_and_swap;
using rex::memory::store_and_swap;

constexpr uint32_t kHello = 0x47545048, kGame = 0x47545044;
constexpr uint32_t kHeader = 8, kNameBytes = 16;
constexpr uint32_t kHelloBytes = kHeader + 8 + kNameBytes + kXnaddrBytes + kSessionBytes;
constexpr uint32_t kLargest = 2048;
constexpr auto kHelloEvery = std::chrono::milliseconds(500);
constexpr auto kLostAfter = std::chrono::seconds(10);
constexpr uint64_t kOnlineXuid = 0x0009000000000000;
constexpr uint32_t kOnlineNet = 10u << 24;
constexpr uint32_t kInviteAccepted = 0x02000002;

struct Link {
  std::mutex mutex;
  std::condition_variable arrived;
  std::atomic<uint64_t> arrivals{0};
  std::map<uint16_t, uint32_t> sockets;
  std::optional<Player> peer;
  Clock::time_point heard{};
  bool hosts = false;
  SessionInfo session{};
  int fd = -1;
  sockaddr_in to{};
  std::thread thread;
  std::atomic<bool> stop{false};
};

Link g;

std::array<uint8_t, 6> Identity() {
  std::array<uint8_t, 6> id{};
  const std::filesystem::path path = rex::Runtime::instance()->user_data_root() / "online" / "me.bin";
  if (std::ifstream(path, std::ios::binary).read(reinterpret_cast<char*>(id.data()), id.size())) return id;
  std::random_device random;
  for (uint8_t& byte : id) byte = uint8_t(1 + random() % 254);
  std::filesystem::create_directories(path.parent_path());
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(id.data()), id.size());
  return id;
}

Player MakeMe() {
  const std::array<uint8_t, 6> id = Identity();
  Player me;
  me.ip = kOnlineNet | uint32_t(id[0]) << 16 | uint32_t(id[1]) << 8 | id[2];
  me.xuid = kOnlineXuid;
  for (int i = 0; i < 6; ++i) me.xuid |= uint64_t(id[i]) << (40 - 8 * i);
  me.name = REXCVAR_GET(gtav_online_name);
  if (me.name.empty()) me.name = rex::system::kernel_state()->user_profile()->name();
  me.name.resize(std::min<size_t>(me.name.size(), kNameBytes - 1));
  store_and_swap<uint32_t>(me.xnaddr.data(), me.ip);
  store_and_swap<uint32_t>(me.xnaddr.data() + 4, me.ip);
  store_and_swap<uint16_t>(me.xnaddr.data() + 8, uint16_t(3074));
  std::copy(id.begin(), id.end(), me.xnaddr.begin() + 10);
  me.xnaddr[10] = 0;
  std::copy(id.begin(), id.end(), me.xnaddr.begin() + 16);
  return me;
}

void SayHello() {
  std::array<uint8_t, kHelloBytes> out{};
  store_and_swap<uint32_t>(out.data(), kHello);
  uint8_t* at = out.data() + kHeader;
  store_and_swap<uint64_t>(at, Me().xuid);
  std::memcpy(at + 8, Me().name.data(), Me().name.size());
  std::memcpy(at + 8 + kNameBytes, Me().xnaddr.data(), kXnaddrBytes);
  {
    std::lock_guard lock(g.mutex);
    out[4] = g.hosts;
    std::memcpy(at + 8 + kNameBytes + kXnaddrBytes, g.session.data(), kSessionBytes);
  }
  sendto(g.fd, out.data(), out.size(), 0, reinterpret_cast<const sockaddr*>(&g.to), sizeof(g.to));
}

void HearHello(const uint8_t* in) {
  Player peer;
  const uint8_t* at = in + kHeader;
  peer.hosts = in[4];
  peer.xuid = load_and_swap<uint64_t>(at);
  const char* name = reinterpret_cast<const char*>(at + 8);
  peer.name.assign(name, strnlen(name, kNameBytes));
  std::memcpy(peer.xnaddr.data(), at + 8 + kNameBytes, kXnaddrBytes);
  std::memcpy(peer.session.data(), at + 8 + kNameBytes + kXnaddrBytes, kSessionBytes);
  peer.ip = load_and_swap<uint32_t>(peer.xnaddr.data());
  std::lock_guard lock(g.mutex);
  if (!g.peer || g.peer->xuid != peer.xuid || g.peer->hosts != peer.hosts || g.peer->session != peer.session)
    REXSYS_INFO("[online] the other copy: {}, {:016X}, {}", peer.name, peer.xuid,
                peer.hosts ? "has a session" : "no session");
  g.peer = std::move(peer);
  g.heard = Clock::now();
}

void Deliver(uint32_t from_ip, uint16_t from_port, uint16_t to_port, const uint8_t* data, uint32_t size) {
  uint32_t handle = 0;
  {
    std::lock_guard lock(g.mutex);
    const auto it = g.sockets.find(to_port);
    if (it == g.sockets.end()) return;
    handle = it->second;
  }
  auto socket = rex::system::kernel_state()->object_table()->LookupObject<rex::system::XSocket>(handle);
  if (!socket) return;
  socket->QueuePacket(from_ip, from_port, data, size);
  {
    std::lock_guard lock(g.mutex);
    ++g.arrivals;
  }
  g.arrived.notify_all();
}

void Listen() {
  rex::thread::set_current_thread_name("GTA Online peer");
  std::array<uint8_t, kLargest> in;
  Clock::time_point hello{};
  while (!g.stop) {
    if (const auto now = Clock::now(); now - hello >= kHelloEvery) {
      hello = now;
      SayHello();
    }
    pollfd wait{g.fd, POLLIN, 0};
    if (poll(&wait, 1, 50) <= 0) continue;
    sockaddr_in from{};
    socklen_t length = sizeof(from);
    const ssize_t size =
        recvfrom(g.fd, in.data(), in.size(), 0, reinterpret_cast<sockaddr*>(&from), &length);
    if (size < ssize_t(kHeader) || from.sin_addr.s_addr != g.to.sin_addr.s_addr || from.sin_port != g.to.sin_port)
      continue;
    const uint32_t kind = load_and_swap<uint32_t>(in.data());
    if (kind == kHello && size == kHelloBytes) {
      HearHello(in.data());
    } else if (kind == kGame) {
      const auto peer = Peer();
      if (peer)
        Deliver(peer->ip, load_and_swap<uint16_t>(in.data() + 4), load_and_swap<uint16_t>(in.data() + 6),
                in.data() + kHeader, uint32_t(size) - kHeader);
    }
  }
}

}  // namespace

namespace gtav::online {

const Player& Me() {
  static const Player me = MakeMe();
  return me;
}

std::optional<Player> Peer() {
  std::lock_guard lock(g.mutex);
  return g.peer;
}

Reach PeerReach(uint32_t ip) {
  std::lock_guard lock(g.mutex);
  if (!g.peer) return Reach::kWaiting;
  if (g.peer->ip != ip) return Reach::kNobody;
  return Clock::now() - g.heard < kLostAfter ? Reach::kHeard : Reach::kLost;
}

void StartPeer() {
  const int port = REXCVAR_GET(gtav_peer_port), to = REXCVAR_GET(gtav_peer_to);
  if (g.fd >= 0 || !port || !to) return;
  sockaddr_in here{};
  here.sin_family = AF_INET;
  here.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  here.sin_port = htons(uint16_t(port));
  g.to = here;
  g.to.sin_port = htons(uint16_t(to));
  g.fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (bind(g.fd, reinterpret_cast<const sockaddr*>(&here), sizeof(here)) != 0) {
    REXSYS_ERROR("[online] UDP port {} on 127.0.0.1 is taken: no second copy", port);
    close(g.fd);
    g.fd = -1;
    return;
  }
  REXSYS_INFO("[online] this copy: {}, {:016X}, 127.0.0.1:{}, the other on {}", Me().name, Me().xuid, port, to);
  g.stop = false;
  g.thread = std::thread(Listen);
}

void StopPeer() {
  if (g.fd < 0) return;
  g.stop = true;
  g.thread.join();
  close(g.fd);
  g.fd = -1;
  std::lock_guard lock(g.mutex);
  g.peer.reset();
  g.hosts = false;
}

void PollJoin() {
  if (!REXCVAR_GET(gtav_peer_join)) return;
  const auto peer = Peer();
  if (!peer || !peer->hosts) return;
  REXCVAR_SET(gtav_peer_join, false);
  REXSYS_INFO("[online] joining {}", peer->name);
  rex::system::kernel_state()->BroadcastNotification(kInviteAccepted, 0);
}

void SocketBound(uint16_t port, uint32_t handle) {
  std::lock_guard lock(g.mutex);
  g.sockets[port] = handle;
}

void SocketClosed(uint32_t handle) {
  {
    std::lock_guard lock(g.mutex);
    std::erase_if(g.sockets, [&](const auto& entry) { return entry.second == handle; });
    ++g.arrivals;
  }
  g.arrived.notify_all();
}

bool SendGame(uint32_t to_ip, uint16_t from_port, uint16_t to_port, const uint8_t* data, uint32_t size) {
  if (to_ip == Me().ip) {
    Deliver(to_ip, from_port, to_port, data, size);
    return true;
  }
  const auto peer = Peer();
  if (!peer || peer->ip != to_ip || size > kLargest - kHeader) return false;
  std::array<uint8_t, kLargest> out;
  store_and_swap<uint32_t>(out.data(), kGame);
  store_and_swap<uint16_t>(out.data() + 4, from_port);
  store_and_swap<uint16_t>(out.data() + 6, to_port);
  std::memcpy(out.data() + kHeader, data, size);
  sendto(g.fd, out.data(), kHeader + size, 0, reinterpret_cast<const sockaddr*>(&g.to), sizeof(g.to));
  return true;
}

uint64_t Arrivals() { return g.arrivals; }

void WaitArrival(uint64_t seen, Clock::time_point until) {
  std::unique_lock lock(g.mutex);
  g.arrived.wait_until(lock, until, [&] { return g.arrivals != seen; });
}

}  // namespace gtav::online

namespace rex::system::xam {

uint64_t OnlineXuid() { return gtav::online::Me().xuid; }

std::string OnlineName() { return gtav::online::Me().name; }

void HostSession(uint32_t flags, uint8_t* info, const uint8_t* key) {
  std::random_device random;
  for (int i = 0; i < 8; ++i) info[i] = uint8_t(random());
  info[0] = 0x80;
  std::memcpy(info + 8, gtav::online::Me().xnaddr.data(), gtav::online::kXnaddrBytes);
  std::memcpy(info + 8 + gtav::online::kXnaddrBytes, key, 16);
  std::lock_guard lock(g.mutex);
  g.hosts = true;
  std::memcpy(g.session.data(), info, gtav::online::kSessionBytes);
  REXSYS_INFO("[online] session {:016X} created, flags {:X}", memory::load_and_swap<uint64_t>(info), flags);
}

uint32_t AcceptedInvite(uint32_t arguments) {
  constexpr uint32_t kSuccess = 0, kFail = 0x80004005;
  const auto peer = gtav::online::Peer();
  if (!peer || !peer->hosts) return kFail;
  auto* guest = rex::system::kernel_memory();
  uint8_t* out = guest->TranslateVirtual(memory::load_and_swap<uint32_t>(guest->TranslateVirtual(arguments + 28)));
  memory::store_and_swap<uint64_t>(out, OnlineXuid());
  memory::store_and_swap<uint64_t>(out + 8, peer->xuid);
  memory::store_and_swap<uint32_t>(out + 16, rex::system::kernel_state()->title_id());
  std::memcpy(out + 20, peer->session.data(), gtav::online::kSessionBytes);
  memory::store_and_swap<uint32_t>(out + 80, 1);
  REXSYS_INFO("[online] the game took the invitation of {}", peer->name);
  return kSuccess;
}

}  // namespace rex::system::xam
