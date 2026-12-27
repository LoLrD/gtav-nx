#include "online_peer.h"

#include "net/join_code.h"
#include "net/online_link.h"
#include "net/relay_wire.h"
#include "net/system_link.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/online_play.h>
#include <rex/system/xmemory.h>
#include <rex/system/xsocket.h>
#include <rex/thread.h>

#include <arpa/inet.h>
#if REX_PLATFORM_SWITCH
#include <switch.h>
#else
#include <ifaddrs.h>
#include <net/if.h>
#endif
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <condition_variable>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <random>
#include <thread>
#include <vector>

REXCVAR_DEFINE_INT32(gtav_peer_port, 0, "GTAV",
                     "GTA Online with a second copy on this machine: this copy's UDP port on 127.0.0.1; 0 = alone");
REXCVAR_DEFINE_INT32(gtav_peer_to, 0, "GTAV",
                     "GTA Online with a second copy on this machine: the other copy's UDP port on 127.0.0.1");
REXCVAR_DEFINE_BOOL(gtav_peer_join, false, "GTAV",
                    "Join the other copy's session as if its invitation had been accepted, then the setting goes back "
                    "to false");
REXCVAR_DEFINE_BOOL(gtav_peer_log, false, "GTAV", "Log what GTA Online asks of the console's network and what goes to the other copy");
REXCVAR_DEFINE_BOOL(gtav_online_internet, false, "GTAV",
                    "GTA Online with a second console over the internet: the settings net_online_* say which outside "
                    "servers may be asked");
REXCVAR_DEFINE_STRING(gtav_online_code, "", "GTAV",
                      "With gtav_online_internet: host makes a join code, a join code joins its host");
REXCVAR_DEFINE_STRING(gtav_online_name, "", "GTAV", "The player's name in GTA Online; empty = the profile's name");

namespace {

using namespace gtav::online;
using Clock = std::chrono::steady_clock;
using rex::memory::load_and_swap;
using rex::memory::store_and_swap;

constexpr uint32_t kHello = 0x47545048, kGame = 0x47545044;
constexpr uint32_t kHeader = 8, kNameBytes = 16;
constexpr uint32_t kTagBytes = 8;
constexpr uint8_t kVersion = 1;
constexpr uint32_t kHelloBytes = kHeader + kTagBytes + 8 + kNameBytes + kXnaddrBytes + kSessionBytes;
constexpr uint32_t kLargest = 2048;
constexpr auto kHelloEvery = std::chrono::milliseconds(500);
constexpr auto kLostAfter = std::chrono::seconds(10);
constexpr uint64_t kOnlineXuid = 0x0009000000000000;
constexpr uint32_t kOnlineNet = 10u << 24;
constexpr uint32_t kInviteAccepted = 0x02000002;
constexpr uint16_t kGamePort = 1000, kInternetPort = 31000;
constexpr size_t kMostPlaces = 8;

struct Place {
  uint32_t ip = 0;
  uint16_t port = 0;
  bool heard = false;
};

struct Link {
  std::mutex mutex;
  std::condition_variable arrived;
  std::atomic<uint64_t> arrivals{0};
  std::atomic<bool> another_version{false};
  std::map<uint16_t, uint32_t> sockets;
  std::optional<Player> peer;
  Clock::time_point heard{};
  bool hosts = false;
  SessionInfo session{};
  int fd = -1;
  uint16_t port = 0;
  bool internet = false;
  bool makes_code = false;
  std::vector<Place> places;
  std::optional<Place> best;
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

uint64_t Tag() {
  if (!g.internet) return 0;
  const uint32_t host = g.makes_code ? rex::system::online::PublicAddress() : rex::system::online::Target();
  return host ? rex::system::relay_wire::Hash64(rex::system::join_code::Plain(host)) : 0;
}

void SendTo(const Place& place, const uint8_t* data, size_t size) {
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(place.ip);
  to.sin_port = htons(place.port);
  sendto(g.fd, data, size, 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
}

void AddPlace(uint32_t ip, uint16_t port) {
  std::lock_guard lock(g.mutex);
  const auto same = [&](const Place& p) { return p.ip == ip && p.port == port; };
  if (g.places.size() < kMostPlaces && std::none_of(g.places.begin(), g.places.end(), same))
    g.places.push_back({ip, port});
}

void MarkHeard(uint32_t ip, uint16_t port) {
  std::lock_guard lock(g.mutex);
  for (Place& p : g.places)
    if (p.ip == ip && p.port == port) p.heard = true;
}

void SayHello() {
  std::array<uint8_t, kHelloBytes> out{};
  store_and_swap<uint32_t>(out.data(), kHello);
  store_and_swap<uint64_t>(out.data() + kHeader, Tag());
  uint8_t* at = out.data() + kHeader + kTagBytes;
  store_and_swap<uint64_t>(at, Me().xuid);
  std::memcpy(at + 8, Me().name.data(), Me().name.size());
  std::memcpy(at + 8 + kNameBytes, Me().xnaddr.data(), kXnaddrBytes);
  std::vector<Place> places;
  {
    std::lock_guard lock(g.mutex);
    out[4] = g.hosts;
    out[5] = kVersion;
    std::memcpy(at + 8 + kNameBytes + kXnaddrBytes, g.session.data(), kSessionBytes);
    places = g.best ? std::vector<Place>{*g.best} : g.places;
  }
  for (const Place& place : places) SendTo(place, out.data(), out.size());
}

void HearHello(const uint8_t* in, uint32_t size, const Place& from) {
  if (load_and_swap<uint64_t>(in + kHeader) != Tag()) return;
  g.another_version = in[5] != kVersion || size != kHelloBytes;
  if (g.another_version) return;
  Player peer;
  const uint8_t* at = in + kHeader + kTagBytes;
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
  g.best = from;
  g.heard = Clock::now();
}

bool FromPeer(const Place& from) {
  std::lock_guard lock(g.mutex);
  return g.best && g.best->ip == from.ip && g.best->port == from.port;
}

bool Known(const Place& from) {
  std::lock_guard lock(g.mutex);
  return std::any_of(g.places.begin(), g.places.end(),
                     [&](const Place& p) { return p.ip == from.ip && p.port == from.port; });
}

void SayCode() {
  static uint32_t said = 0;
  const uint32_t ip = rex::system::online::PublicAddress();
  if (!g.makes_code || !ip || ip == said) return;
  said = ip;
  REXSYS_INFO("[online] join code: {}", rex::system::join_code::Make(ip));
}

void Deliver(uint32_t from_ip, uint16_t from_port, uint16_t to_port, const uint8_t* data, uint32_t size) {
  uint32_t handle = 0;
  {
    std::lock_guard lock(g.mutex);
    const auto it = g.sockets.find(to_port);
    NoteNet(fmt::format("arrived for port {} from port {}{}", to_port, from_port,
                        it == g.sockets.end() ? ", nobody listens there" : ""));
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
      SayCode();
    }
    pollfd wait{g.fd, POLLIN, 0};
    if (poll(&wait, 1, 50) <= 0) continue;
    sockaddr_in address{};
    socklen_t length = sizeof(address);
    const ssize_t size =
        recvfrom(g.fd, in.data(), in.size(), 0, reinterpret_cast<sockaddr*>(&address), &length);
    if (size < ssize_t(kHeader)) continue;
    const Place from{ntohl(address.sin_addr.s_addr), ntohs(address.sin_port)};
    if (g.internet) {
      using rex::system::online::Datagram;
      const Datagram kind = rex::system::online::Classify(g.port, from.ip, from.port, in.data(), int(size));
      if (kind == Datagram::kPunch) MarkHeard(from.ip, from.port);
      if (kind != Datagram::kTitle) continue;
    } else if (!Known(from)) {
      continue;
    }
    const uint32_t kind = load_and_swap<uint32_t>(in.data());
    if (kind == kHello && size >= ssize_t(kHeader + kTagBytes)) {
      HearHello(in.data(), uint32_t(size), from);
    } else if (kind == kGame && FromPeer(from)) {
      Deliver(Peer()->ip, load_and_swap<uint16_t>(in.data() + 4), load_and_swap<uint16_t>(in.data() + 6),
              in.data() + kHeader, uint32_t(size) - kHeader);
    }
  }
}

bool SocketsReady() {
#if REX_PLATFORM_SWITCH
  static const Result started = socketInitializeDefault();
  static const bool ready =
      R_SUCCEEDED(started) || started == MAKERESULT(Module_Libnx, LibnxError_AlreadyInitialized);
  return ready;
#else
  return true;
#endif
}

bool Open(uint32_t ip, uint16_t port) {
  if (!SocketsReady()) {
    REXSYS_ERROR("[online] the console's sockets did not start");
    return false;
  }
  sockaddr_in here{};
  here.sin_family = AF_INET;
  here.sin_addr.s_addr = htonl(ip);
  here.sin_port = htons(port);
  g.fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (g.fd >= 0 && bind(g.fd, reinterpret_cast<const sockaddr*>(&here), sizeof(here)) == 0) {
    g.port = port;
    return true;
  }
  REXSYS_ERROR("[online] UDP port {} is not free: no second player", port);
  if (g.fd >= 0) close(g.fd);
  g.fd = -1;
  return false;
}

void StartInternet(const std::string& code) {
  using rex::system::online::Role;
  uint32_t host = 0;
  g.makes_code = code == "host";
  if (!g.makes_code) {
    const auto read = rex::system::join_code::Read(code, &host);
    if (read != rex::system::join_code::Result::kOk) {
      REXSYS_WARN("[online] {}", rex::system::join_code::Describe(read));
      return;
    }
  }
  if (!Open(INADDR_ANY, kInternetPort)) return;
  g.internet = true;
  g.stop = false;
  g.thread = std::thread(Listen);
  rex::system::online::Start(g.makes_code ? Role::kHost : Role::kJoin, host);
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

bool PeerIsAnotherVersion() { return g.another_version; }

void StartPeer() {
  if (g.fd >= 0) return;
  g.another_version = false;
  const int port = REXCVAR_GET(gtav_peer_port), to = REXCVAR_GET(gtav_peer_to);
  if (!port || !to) {
    if (REXCVAR_GET(gtav_online_internet) && !REXCVAR_GET(gtav_online_code).empty())
      StartInternet(REXCVAR_GET(gtav_online_code));
    return;
  }
  if (!Open(INADDR_LOOPBACK, uint16_t(port))) return;
  AddPlace(INADDR_LOOPBACK, uint16_t(to));
  REXSYS_INFO("[online] this copy: {}, {:016X}, 127.0.0.1:{}, the other on {}", Me().name, Me().xuid, port, to);
  g.stop = false;
  g.thread = std::thread(Listen);
}

void StopPeer() {
  if (g.fd < 0) return;
  if (g.internet) rex::system::online::Shutdown();
  g.stop = true;
  g.thread.join();
  close(g.fd);
  g.fd = -1;
  g.internet = false;
  std::lock_guard lock(g.mutex);
  g.places.clear();
  g.best.reset();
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
  Place place;
  {
    std::lock_guard lock(g.mutex);
    if (!g.peer || g.peer->ip != to_ip || !g.best || size > kLargest - kHeader) return false;
    place = *g.best;
  }
  std::array<uint8_t, kLargest> out;
  store_and_swap<uint32_t>(out.data(), kGame);
  store_and_swap<uint16_t>(out.data() + 4, from_port);
  store_and_swap<uint16_t>(out.data() + 6, to_port);
  std::memcpy(out.data() + kHeader, data, size);
  SendTo(place, out.data(), kHeader + size);
  return true;
}

uint64_t Arrivals() { return g.arrivals; }

void NoteNet(const std::string& line) {
  if (!REXCVAR_GET(gtav_peer_log)) return;
  static std::mutex mutex;
  static std::map<std::string, uint64_t> lines;
  std::lock_guard lock(mutex);
  if (const uint64_t count = ++lines[line]; std::has_single_bit(count))
    REXSYS_INFO("[online] net: {}, {} so far", line, count);
}

void WaitArrival(uint64_t seen, Clock::time_point until) {
  std::unique_lock lock(g.mutex);
  g.arrived.wait_until(lock, until, [&] { return g.arrivals != seen; });
}

}  // namespace gtav::online

namespace rex::system::system_link {

uint16_t HostPort(uint16_t) { return g.port; }

uint16_t GuestPort(uint16_t) { return kGamePort; }

bool LanAddress(uint32_t* ip, uint32_t* mask) {
#if REX_PLATFORM_SWITCH
  *ip = ntohl(uint32_t(gethostid()));
  if (mask) *mask = 0xFFFFFF00;
  return *ip && *ip != INADDR_LOOPBACK;
#else
  ifaddrs* all = nullptr;
  if (getifaddrs(&all) != 0) return false;
  *ip = 0;
  for (const ifaddrs* i = all; i && !*ip; i = i->ifa_next) {
    if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK))
      continue;
    *ip = ntohl(reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr);
    if (mask) *mask = ntohl(reinterpret_cast<const sockaddr_in*>(i->ifa_netmask)->sin_addr.s_addr);
  }
  freeifaddrs(all);
  return *ip != 0;
#endif
}

int SendFromPort(uint16_t, uint32_t ip, uint16_t port, const uint8_t* data, uint32_t size) {
  if (g.fd < 0) return -1;
  SendTo({ip, port}, data, size);
  return int(size);
}

void SeedInternetPeer(uint32_t ip, uint16_t, uint16_t port, uint64_t) { AddPlace(ip, port); }

void NameConsoleLan(uint32_t, uint64_t, uint32_t lan_ip) { AddPlace(lan_ip, g.port); }

bool HeardInternetPeer(uint32_t ip, uint16_t port, uint16_t* guest_port) {
  *guest_port = kGamePort;
  std::lock_guard lock(g.mutex);
  return std::any_of(g.places.begin(), g.places.end(),
                     [&](const Place& p) { return p.heard && p.ip == ip && p.port == port; });
}

void ForgetInternetPeers() {
  std::lock_guard lock(g.mutex);
  g.places.clear();
  g.best.reset();
  g.peer.reset();
}

int64_t OpenSideSocket(uint16_t, bool* bound) {
  *bound = false;
  return -1;
}

void CloseSideSocket(int64_t) {}

void PumpSideSocket() {}

}  // namespace rex::system::system_link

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
