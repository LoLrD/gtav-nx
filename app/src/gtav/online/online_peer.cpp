#include "online_peer.h"

#include "net/bad_line.h"
#include "net/game_packet.h"
#include "net/gamer_name.h"
#include "net/meeting.h"
#include "net/room_code.h"
#include "net/router_port.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/memory/utils.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/online_play.h>
#include <rex/system/xmemory.h>
#include <rex/system/xsocket.h>
#include <rex/system_user.h>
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
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

REXCVAR_DECLARE(std::string, xam_player_name);

REXCVAR_DEFINE_INT32(gtav_peer_port, 0, "GTAV",
                     "GTA Online with a second copy on this machine: this copy's UDP port on 127.0.0.1; 0 = alone");
REXCVAR_DEFINE_INT32(gtav_peer_to, 0, "GTAV",
                     "GTA Online with a second copy on this machine: the other copy's UDP port on 127.0.0.1");
REXCVAR_DEFINE_BOOL(gtav_peer_join, false, "GTAV",
                    "Join the other copy's session as if its invitation had been accepted, then the setting goes back "
                    "to false");
REXCVAR_DEFINE_BOOL(gtav_peer_log, false, "GTAV", "Log what GTA Online asks of the console's network and what goes to the other copy");
REXCVAR_DEFINE_BOOL(gtav_online_internet, true, "GTAV",
                    "GTA Online with a friend over the internet: the port's menu offers to create a game and to join by "
                    "code; nothing is sent before one of them is chosen");
REXCVAR_DEFINE_BOOL(gtav_online_upnp, true, "GTAV",
                    "When a friend is in the room but nothing gets through for 8 s, ask the router (UPnP) to open one port "
                    "for two minutes at a time until the game with friends is over; false: never ask the router");
REXCVAR_DEFINE_STRING(gtav_online_stun, "stun.cloudflare.com:3478 stun.l.google.com:19302", "GTAV",
                      "The STUN servers that tell this console its own internet address, separated by spaces");
REXCVAR_DEFINE_STRING(gtav_online_rooms, "test.mosquitto.org:1883 broker.emqx.io:1883", "GTAV",
                      "The public MQTT brokers where two consoles leave each other their sealed addresses, separated by "
                      "spaces");
REXCVAR_DEFINE_STRING(gtav_online_code, "", "GTAV",
                      "With gtav_online_internet: host opens a room with a new code, a code enters its room");
REXCVAR_DEFINE_INT32(gtav_online_test_lost, 0, "GTAV", "Test hook: this many of 100 packets to the friend are lost");
REXCVAR_DEFINE_INT32(gtav_online_test_delay, 0, "GTAV",
                     "Test hook: packets to the friend leave this many ms late, and up to half as much again at random");
REXCVAR_DEFINE_INT32(gtav_online_test_block, 0, "GTAV",
                     "Test hook: packets to this UDP port go nowhere, as if the routers did not let them through; 0 = none");
REXCVAR_DEFINE_BOOL(gtav_online_test_files, false, "GTAV", "Test hook: this copy tells the others that its game files are not like theirs");
REXCVAR_DEFINE_STRING(gtav_online_name, "", "GTAV", "The player's name in GTA Online; empty = the profile's name");

namespace {

using namespace gtav::online;
using Clock = std::chrono::steady_clock;
using rex::memory::load_and_swap;
using rex::memory::store_and_swap;

constexpr uint32_t kHello = 0x47545048;
constexpr uint32_t kHeader = 8, kNameBytes = 16;
constexpr uint8_t kVersion = 3;
constexpr uint32_t kHelloFiles = kHeader + 8 + kNameBytes + kXnaddrBytes + kSessionBytes;
constexpr uint32_t kHelloClock = kHelloFiles + kGameFileNumbers * 4, kHelloBytes = kHelloClock + 8;
constexpr uint32_t kLargest = 2048;
constexpr uint32_t kXnaddrIdentity = 16;
constexpr auto kHelloEvery = std::chrono::milliseconds(500);
constexpr auto kQuietAfter = std::chrono::seconds(2), kLostAfter = std::chrono::seconds(10), kForgottenAfter = std::chrono::seconds(120);
constexpr uint64_t kOnlineXuid = 0x0009000000000000;
constexpr uint32_t kOnlineNet = 10u << 24;
constexpr uint32_t kInviteAccepted = 0x02000002;
constexpr uint16_t kInternetPort = 31000;

using Place = Meeting::Place;
using Member = Meeting::Member;

struct Known {
  Player player;
  Clock::time_point heard{};
  Allowance allowance{600, 300};
};

struct Link {
  std::mutex mutex;
  std::condition_variable arrived;
  std::atomic<uint64_t> arrivals{0};
  std::atomic<Clock::time_point> another_version{};
  std::atomic<bool> no_random{false};
  std::map<uint16_t, uint32_t> sockets;
  std::map<Member, Known> players;
  bool hosts = false;
  SessionInfo session{};
  GameFiles files{};
  uint64_t clock = 0;
  int fd = -1;
  uint16_t port = 0;
  std::optional<Place> other_copy;
  std::string code;
  std::shared_ptr<Meeting> meeting;
  BadLine bad_line;
  std::thread thread;
  std::atomic<bool> stop{false};

  ~Link() {
    stop = true;
    if (thread.joinable()) thread.join();
  }
};

Link g;

uint64_t SinceStart() {
  return uint64_t(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count());
}

using Identity = std::array<uint8_t, 6>;

std::filesystem::path IdentityFile() { return rex::Runtime::instance()->user_data_root() / "online" / "me.bin"; }

std::optional<Identity> KeptIdentity() {
  Identity id{};
  if (std::ifstream(IdentityFile(), std::ios::binary).read(reinterpret_cast<char*>(id.data()), id.size())) return id;
  return std::nullopt;
}

Identity NewIdentity() {
  Identity id;
  seal::Random(id);
  for (uint8_t& byte : id) byte = uint8_t(1 + byte % 254);
  return id;
}

void KeepIdentity() {
  if (KeptIdentity()) return;
  std::filesystem::create_directories(IdentityFile().parent_path());
  std::ofstream(IdentityFile(), std::ios::binary)
      .write(reinterpret_cast<const char*>(Me().xnaddr.data()) + kXnaddrIdentity, sizeof(Identity));
}

std::string WantedName() {
  if (std::string name = REXCVAR_GET(gtav_online_name); !name.empty()) return name;
  if (REXCVAR_GET(xam_player_name).empty())
    if (std::string name = rex::SystemUserName(); !name.empty()) return name;
  return rex::system::kernel_state()->user_profile()->name();
}

Player MakeMe() {
  const auto kept = KeptIdentity();
  const Identity id = kept ? *kept : NewIdentity();
  Player me;
  me.ip = kOnlineNet | uint32_t(id[0]) << 16 | uint32_t(id[1]) << 8 | id[2];
  me.xuid = kOnlineXuid;
  for (int i = 0; i < 6; ++i) me.xuid |= uint64_t(id[i]) << (40 - 8 * i);
  me.name = gtav::online::GamerName(WantedName(), me.ip & 0xFFFF);
  store_and_swap<uint32_t>(me.xnaddr.data(), me.ip);
  store_and_swap<uint32_t>(me.xnaddr.data() + 4, me.ip);
  store_and_swap<uint16_t>(me.xnaddr.data() + 8, uint16_t(3074));
  std::copy(id.begin(), id.end(), me.xnaddr.begin() + 10);
  me.xnaddr[10] = 0;
  std::copy(id.begin(), id.end(), me.xnaddr.begin() + kXnaddrIdentity);
  return me;
}

void SendOut(const Place& place, seal::View data) {
  sockaddr_in to{};
  to.sin_family = AF_INET;
  to.sin_addr.s_addr = htonl(place.ip);
  to.sin_port = htons(place.port);
  sendto(g.fd, data.data(), data.size(), 0, reinterpret_cast<const sockaddr*>(&to), sizeof(to));
}

void Throw(const Place& place, seal::View data) {
  if (place.port == REXCVAR_GET(gtav_online_test_block)) return;
  const int lost = REXCVAR_GET(gtav_online_test_lost), delay = REXCVAR_GET(gtav_online_test_delay);
  if (!lost && !delay) return SendOut(place, data);
  g.bad_line.Carry(place, data, lost, delay, delay / 2, SendOut);
}

void SayToAll(seal::View data) {
  std::shared_ptr<Meeting> meeting;
  std::optional<Place> other_copy;
  {
    std::lock_guard lock(g.mutex);
    meeting = g.meeting;
    other_copy = g.other_copy;
  }
  if (meeting) meeting->SayToAll(data);
  if (other_copy) Throw(*other_copy, data);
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
    out[5] = kVersion;
    std::memcpy(at + 8 + kNameBytes + kXnaddrBytes, g.session.data(), kSessionBytes);
    for (uint32_t i = 0; i < kGameFileNumbers; ++i) store_and_swap<uint32_t>(out.data() + kHelloFiles + i * 4, g.files[i]);
    store_and_swap<uint64_t>(out.data() + kHelloClock, g.clock ? g.clock + SinceStart() : 0);
  }
  SayToAll(out);
}

void HearHello(const Member& from, seal::View in) {
  if (in[5] != kVersion || in.size() != kHelloBytes) {
    g.another_version = Clock::now();
    return;
  }
  Player peer;
  const uint8_t* at = in.data() + kHeader;
  peer.hosts = in[4];
  peer.xuid = load_and_swap<uint64_t>(at);
  for (const uint8_t* c = at + 8; c < at + 8 + kNameBytes && *c; ++c) peer.name += *c < ' ' ? '?' : char(*c);
  std::memcpy(peer.xnaddr.data(), at + 8 + kNameBytes, kXnaddrBytes);
  std::memcpy(peer.session.data(), at + 8 + kNameBytes + kXnaddrBytes, kSessionBytes);
  for (uint32_t i = 0; i < kGameFileNumbers; ++i) peer.files[i] = load_and_swap<uint32_t>(in.data() + kHelloFiles + i * 4);
  if (const uint64_t clock = load_and_swap<uint64_t>(in.data() + kHelloClock)) peer.clock = clock - SinceStart();
  peer.ip = load_and_swap<uint32_t>(peer.xnaddr.data());
  if (peer.xuid >> 48 != kOnlineXuid >> 48 || peer.xuid == Me().xuid || peer.ip >> 24 != kOnlineNet >> 24 ||
      peer.ip == Me().ip)
    return NoteNet("a greeting with wrong names");
  std::lock_guard lock(g.mutex);
  if (g.stop) return;
  peer.direct = !g.meeting || g.meeting->Direct(from);
  const auto now = Clock::now();
  std::erase_if(g.players, [&](const auto& it) {
    return it.first != from && (now - it.second.heard > kForgottenAfter || (it.second.player.ip == peer.ip && now - it.second.heard > kLostAfter));
  });
  if (std::ranges::any_of(g.players, [&](const auto& it) {
        return it.first != from && (it.second.player.ip == peer.ip || it.second.player.xuid == peer.xuid);
      }))
    return NoteNet("a greeting with somebody else's names");
  Known& known = g.players[from];
  if (known.player.xuid != peer.xuid || known.player.hosts != peer.hosts || known.player.session != peer.session)
    REXSYS_INFO("[online] another player: {}, {}", peer.name, peer.hosts ? "has a session" : "no session");
  known.player = std::move(peer);
  known.heard = now;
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

void Hear(const Member& from, seal::View in) {
  if (MarkOf(in) == kHello) return HearHello(from, in);
  std::optional<GamePacket> packet;
  uint32_t from_ip = 0;
  {
    std::lock_guard lock(g.mutex);
    const auto known = g.players.find(from);
    if (known != g.players.end() && known->second.allowance.Spend(Clock::now()))
      packet = ReadGamePacket(in, [](uint16_t port) { return g.sockets.contains(port); });
    if (known != g.players.end()) from_ip = known->second.player.ip;
  }
  if (!packet) return NoteNet("a packet of a wrong shape, or too many: thrown away");
  Deliver(from_ip, packet->from, packet->to, packet->data.data(), uint32_t(packet->data.size()));
}

std::vector<std::string> Names(const std::string& list) {
  std::istringstream in(list);
  return {std::istream_iterator<std::string>(in), {}};
}

std::vector<Place> HomePlaces() {
  uint32_t ip = 0;
#if REX_PLATFORM_SWITCH
  if (const uint32_t here = uint32_t(gethostid()); here != INADDR_LOOPBACK) ip = ntohl(here);
#else
  ifaddrs* all = nullptr;
  if (getifaddrs(&all) != 0) return {};
  for (const ifaddrs* i = all; i && !ip; i = i->ifa_next)
    if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && !(i->ifa_flags & IFF_LOOPBACK))
      ip = ntohl(reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr);
  freeifaddrs(all);
#endif
  if (!ip || ip == INADDR_LOOPBACK) return {};
  return {{ip, g.port}};
}

void Meet(Meeting::Side side, const std::string& code) {
  const Meeting::Servers servers{Names(REXCVAR_GET(gtav_online_stun)), Names(REXCVAR_GET(gtav_online_rooms))};
  auto meeting = std::make_shared<Meeting>(side, code, HomePlaces(), servers, &Throw);
  std::lock_guard lock(g.mutex);
  g.meeting = std::move(meeting);
}

void Listen() {
  std::array<uint8_t, kLargest> in;
  Clock::time_point hello{};
  std::unique_ptr<RouterPort> router;
  while (!g.stop) {
    const auto meeting = g.meeting;
    if (!router && meeting && REXCVAR_GET(gtav_online_upnp) && meeting->NeedsRouter())
      router = std::make_unique<RouterPort>(g.port, RouterPort::Search{});
    if (const auto port = router ? router->Opened() : std::nullopt) meeting->RouterOpened(*port);
    if (const auto now = Clock::now(); now - hello >= kHelloEvery) {
      hello = now;
      SayHello();
    }
    if (meeting) meeting->Tick();
    g.bad_line.Deliver(SendOut);
    pollfd wait{g.fd, POLLIN, 0};
    if (poll(&wait, 1, REXCVAR_GET(gtav_online_test_delay) ? 3 : 20) <= 0) continue;
    sockaddr_in address{};
    socklen_t length = sizeof(address);
    const ssize_t size =
        recvfrom(g.fd, in.data(), in.size(), 0, reinterpret_cast<sockaddr*>(&address), &length);
    if (size <= 0) continue;
    const Place from{ntohl(address.sin_addr.s_addr), ntohs(address.sin_port)};
    const seal::View data{in.data(), size_t(size)};
    if (meeting) {
      if (const auto word = meeting->Take(from, data)) Hear(word->from, word->data);
    } else if (from == g.other_copy) {
      Hear(Member{}, data);
    }
  }
}

void Run(std::optional<Meeting::Side> side, std::string code) {
  rex::thread::set_current_thread_name("GTA Online peer");
  if (side) Meet(*side, code);
  Listen();
  std::shared_ptr<Meeting> meeting;
  {
    std::lock_guard lock(g.mutex);
    meeting = std::move(g.meeting);
    g.other_copy.reset();
    g.players.clear();
  }
  meeting.reset();
  close(g.fd);
  g.fd = -1;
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

bool OpenRoom(Meeting::Side side, const std::string& code) {
  gtav::online::CloseRoom();
  g.another_version = Clock::time_point{};
  g.no_random = !seal::RandomIsReal();
  if (g.no_random) {
    REXSYS_ERROR("[online] this console gives no real random numbers: the network stays closed");
    return false;
  }
  const int port = REXCVAR_GET(gtav_peer_port);
  if (!Open(INADDR_ANY, port ? uint16_t(port) : kInternetPort)) return false;
  g.stop = false;
  g.thread = std::thread(Run, side, code);
  std::lock_guard lock(g.mutex);
  g.code = code;
  return true;
}

}  // namespace

namespace gtav::online {

const Player& Me() {
  static const Player me = MakeMe();
  return me;
}

std::vector<Player> Players() {
  std::lock_guard lock(g.mutex);
  std::vector<Player> players;
  for (const auto& [member, known] : g.players) players.push_back(known.player);
  return players;
}

std::optional<Player> PlayerAt(uint32_t ip) {
  std::lock_guard lock(g.mutex);
  const auto at = std::ranges::find_if(g.players, [&](const auto& it) { return it.second.player.ip == ip; });
  return at == g.players.end() ? std::nullopt : std::optional(at->second.player);
}

std::optional<Player> RoomHost() {
  std::lock_guard lock(g.mutex);
  const auto host = g.meeting ? g.meeting->RoomHost() : std::optional(Member{});
  const auto at = host ? g.players.find(*host) : g.players.end();
  return at == g.players.end() ? std::nullopt : std::optional(at->second.player);
}

bool KeepsRoom() {
  std::lock_guard lock(g.mutex);
  return g.meeting && g.meeting->Hosting();
}

Reach PeerReach(uint32_t ip) {
  std::lock_guard lock(g.mutex);
  const auto at = std::ranges::find_if(g.players, [&](const auto& it) { return it.second.player.ip == ip; });
  if (at == g.players.end()) return Reach::kWaiting;
  return Clock::now() - at->second.heard < kLostAfter ? Reach::kHeard : Reach::kLost;
}

bool HostIsQuiet() {
  std::lock_guard lock(g.mutex);
  const auto host = g.meeting && !g.meeting->Hosting() ? g.meeting->RoomHost() : std::nullopt;
  const auto at = host ? g.players.find(*host) : g.players.end();
  return at == g.players.end() || Clock::now() - at->second.heard > kQuietAfter;
}

bool PeerIsAnotherVersion() { return Clock::now() - g.another_version.load() < kLostAfter; }

void ShareFiles(const GameFiles& files) {
  std::lock_guard lock(g.mutex);
  g.files = files;
  g.files[0] += REXCVAR_GET(gtav_online_test_files);
}

void ShareClock(uint64_t now_ms) {
  std::lock_guard lock(g.mutex);
  g.clock = now_ms - SinceStart();
}

std::optional<uint64_t> HostClock() {
  std::lock_guard lock(g.mutex);
  const auto host = g.meeting && !g.meeting->Hosting() ? g.meeting->RoomHost() : std::nullopt;
  const auto at = host ? g.players.find(*host) : g.players.end();
  if (at == g.players.end() || !at->second.player.clock || Clock::now() - at->second.heard > kLostAfter) return std::nullopt;
  return at->second.player.clock + SinceStart();
}

std::optional<uint64_t> LatestClock() {
  std::lock_guard lock(g.mutex);
  if (!g.meeting || !g.meeting->Hosting()) return std::nullopt;
  std::optional<uint64_t> latest;
  for (const auto& [member, known] : g.players)
    if (known.player.clock && Clock::now() - known.heard < kLostAfter) latest = std::max(latest.value_or(0), known.player.clock + SinceStart());
  return latest;
}

void StartPeer() {
  CloseRoom();
  KeepIdentity();
  const int port = REXCVAR_GET(gtav_peer_port), to = REXCVAR_GET(gtav_peer_to);
  const std::string wanted = REXCVAR_GET(gtav_online_code);
  if (wanted == "host") {
    InviteFriend();
  } else if (!wanted.empty()) {
    JoinFriend(wanted);
  } else if (port && to) {
    g.stop = false;
    if (!Open(INADDR_LOOPBACK, uint16_t(port))) return;
    g.other_copy = Place{INADDR_LOOPBACK, uint16_t(to)};
    REXSYS_INFO("[online] this copy: {}, {:016X}, 127.0.0.1:{}, the other on {}", Me().name, Me().xuid, port, to);
    g.thread = std::thread(Run, std::nullopt, std::string());
  }
}

std::string InviteFriend() {
  {
    std::lock_guard lock(g.mutex);
    if (!g.code.empty()) return room_code::Show(g.code);
  }
  const std::string code = room_code::Make();
  return OpenRoom(Meeting::Side::kHost, code) ? room_code::Show(code) : std::string();
}

bool JoinFriend(const std::string& typed) {
  const auto code = room_code::Read(typed);
  return code && OpenRoom(Meeting::Side::kGuest, *code);
}

void CloseRoom() {
  g.stop = true;
  if (g.thread.joinable()) g.thread.join();
  std::lock_guard lock(g.mutex);
  g.players.clear();
  g.code.clear();
}

bool FriendHasOtherFiles() {
  std::lock_guard lock(g.mutex);
  return g.files != GameFiles{} && std::ranges::any_of(g.players, [](const auto& it) {
           const GameFiles& theirs = it.second.player.files;
           return theirs != GameFiles{} && theirs != g.files;
         });
}

void StopPeer() {
  g.stop = true;
  std::lock_guard lock(g.mutex);
  g.players.clear();
  g.hosts = false;
  g.code.clear();
}

std::string RoomCode() {
  std::lock_guard lock(g.mutex);
  return g.meeting && g.meeting->RoomOpen() && g.meeting->Hosting() ? room_code::Show(g.code) : std::string();
}

Trouble WhyNoFriend() {
  if (g.no_random) return Trouble::kNoRandom;
  std::lock_guard lock(g.mutex);
  return g.meeting ? g.meeting->Why() : Trouble::kNone;
}

Traffic TakeTraffic() {
  std::lock_guard lock(g.mutex);
  if (!g.meeting) return {};
  const Meeting::Traffic traffic = g.meeting->TakeTraffic();
  return {traffic.came, traffic.lost, traffic.delay ? int(traffic.delay->count()) : -1};
}

void PollJoin() {
  if (!REXCVAR_GET(gtav_peer_join)) return;
  const auto peer = RoomHost();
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
  std::shared_ptr<Meeting> meeting;
  std::optional<Place> other_copy;
  Member to;
  {
    std::lock_guard lock(g.mutex);
    const auto at = std::ranges::find_if(g.players, [&](const auto& it) { return it.second.player.ip == to_ip; });
    if (at == g.players.end() || size > GamePacket::kLargest) return false;
    to = at->first;
    meeting = g.meeting;
    other_copy = g.other_copy;
  }
  std::array<uint8_t, kHeader + GamePacket::kLargest> out;
  store_and_swap<uint32_t>(out.data(), GamePacket::kMark);
  store_and_swap<uint16_t>(out.data() + 4, from_port);
  store_and_swap<uint16_t>(out.data() + 6, to_port);
  std::memcpy(out.data() + kHeader, data, size);
  const seal::View whole = seal::View(out).first(kHeader + size);
  if (meeting) meeting->Say(to, whole);
  if (other_copy) Throw(*other_copy, whole);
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

namespace rex::system::xam {

uint64_t OnlineXuid() { return gtav::online::Me().xuid; }

std::string OnlineName() { return gtav::online::Me().name; }

void HostSession(uint32_t flags, uint8_t* info, const uint8_t* key) {
  gtav::online::seal::Random({info, 8});
  info[0] = 0x80;
  std::memcpy(info + 8, gtav::online::Me().xnaddr.data(), gtav::online::kXnaddrBytes);
  std::memcpy(info + 8 + gtav::online::kXnaddrBytes, key, 16);
  std::lock_guard lock(g.mutex);
  g.hosts = true;
  std::memcpy(g.session.data(), info, gtav::online::kSessionBytes);
  REXSYS_INFO("[online] session {:016X} created, flags {:X}", memory::load_and_swap<uint64_t>(info), flags);
}

void TakeOverSession(uint32_t user, uint32_t info_address) {
  constexpr uint32_t kLocalUsers = 4;
  if (user >= kLocalUsers) {
    REXSYS_INFO("[online] another console takes the session over");
    return;
  }
  std::array<uint8_t, 16> key;
  gtav::online::seal::Random(key);
  HostSession(0, rex::system::kernel_memory()->TranslateVirtual(info_address), key.data());
  REXSYS_INFO("[online] this console takes the session over");
  std::lock_guard lock(g.mutex);
  if (g.meeting) g.meeting->TakeTheRoom();
}

uint32_t AcceptedInvite(uint32_t arguments) {
  constexpr uint32_t kSuccess = 0, kFail = 0x80004005;
  const auto peer = gtav::online::RoomHost();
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
