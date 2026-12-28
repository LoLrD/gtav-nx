#include "game_packet.h"
#include "meeting.h"
#include "mqtt.h"
#include "net.h"
#include "online_time.h"
#include "room_code.h"
#include "room_wire.h"
#include "router_port.h"
#include "seal.h"

#include <signal.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <list>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <thread>

using namespace gtav::online;
using namespace std::chrono_literals;
using room_wire::Place;
using room_wire::Side;
using Clock = std::chrono::steady_clock;

namespace {

constexpr uint32_t kHere = 0x7F000001;
int g_failed = 0;

void Check(bool good, const char* what) {
  std::printf("%s  %s\n", good ? "ok  " : "FAIL", what);
  std::fflush(stdout);
  g_failed += !good;
}

std::string Hex(seal::View data) {
  std::string text;
  for (const uint8_t byte : data) text += {"0123456789abcdef"[byte >> 4], "0123456789abcdef"[byte & 15]};
  return text;
}

seal::Bytes Noise(std::mt19937& random, size_t size) {
  seal::Bytes data(size);
  for (uint8_t& byte : data) byte = uint8_t(random());
  return data;
}

void TestSeal() {
  Check(Hex(seal::Sha256(seal::Of("abc"))) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 (FIPS 180-4)");
  Check(Hex(seal::Hmac(seal::Of("Jefe"), seal::Of("what do ya want for nothing?"))) ==
            "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843",
        "HMAC-SHA-256 (RFC 4231)");
  Check(Hex(seal::Scrypt(seal::Of("pleaseletmein"), seal::Of("SodiumChloride"), 16384, 8, 64)) ==
            "7023bdcb3afd7348461c06cd81fd38ebfda8fbba904f8e3ea9b543f6545da1f2"
            "d5432955613f0fcf62d49705242a9af9e61e85dc0d651e40dfcf017b45575887",
        "scrypt (RFC 7914)");
  seal::Key key;
  for (size_t i = 0; i < key.size(); ++i) key[i] = uint8_t(0x80 + i);
  const seal::Nonce nonce = {7, 0, 0, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0x45, 0x46, 0x47};
  const seal::Bytes open_part = {0x50, 0x51, 0x52, 0x53, 0xc0, 0xc1, 0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7};
  const seal::View plain = seal::Of(
      "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.");
  const seal::Bytes sealed = seal::Close(key, nonce, open_part, plain);
  Check(Hex(seal::View(sealed).last(16)) == "1ae10b594f09e26a7e902ecbd0600691" &&
            Hex(seal::View(sealed).first(16)) == "d31a8d34648e60db7b86afbc53ef7ec2",
        "ChaCha20-Poly1305 (RFC 8439)");
  int let_in = 0;
  for (size_t bit = 0; bit < sealed.size() * 8; ++bit) {
    seal::Bytes bad = sealed;
    bad[bit / 8] ^= uint8_t(1 << bit % 8);
    let_in += seal::Open(key, nonce, open_part, bad).has_value();
  }
  for (size_t size = 0; size < sealed.size(); ++size)
    let_in += seal::Open(key, nonce, open_part, seal::View(sealed).first(size)).has_value();
  Check(!let_in && seal::Open(key, nonce, open_part, sealed), "a sealed message with any bit changed or cut short is refused");
}

void TestCode() {
  std::set<std::string> codes;
  int lost = 0, typos = 0, missed = 0;
  for (int i = 0; i < 20000; ++i) {
    const std::string code = room_code::Make();
    codes.insert(code);
    lost += room_code::Read(room_code::Show(code)) != code;
    for (size_t at = 0; at < code.size(); ++at) {
      std::string wrong = code;
      wrong[at] = room_code::kLetters[(room_code::kLetters.find(code[at]) + 1 + i % 31) % 32];
      ++typos;
      missed += room_code::Read(wrong).has_value();
    }
  }
  Check(codes.size() == 20000 && !lost, "20000 codes, all different, all read back");
  std::printf("      typos of one letter not noticed: %.1f %%\n", 100.0 * missed / typos);
  Check(missed * 25 < typos, "a typo of one letter is noticed 24 times of 25");
  const std::string code = room_code::Make();
  std::string soft;
  for (const char c : code) soft += c == '0' ? 'o' : c == '1' ? 'l' : char(c >= 'A' ? c + 32 : c);
  Check(room_code::Read(soft) == code, "small letters, O for 0 and L for 1 are read");
  Check(!room_code::Read("") && !room_code::Read(code.substr(1)) && !room_code::Read(code + "0") &&
            !room_code::Read("ABCDE-FGHI!") && !room_code::Read(std::string(5000, 'A')),
        "short, long and foreign text is refused");
}

void TestRandom() {
  Check(seal::RandomIsReal(), "two random numbers differ, and neither is the constant one");
  std::mt19937 constant;
  std::string code;
  for (size_t i = 0; i + 1 < room_code::kLength; ++i) code += room_code::kLetters[constant() & 31];
  Check(code == "WPESCZ51T", "the constant generator is the one seen on the Switch");
}

void TestPost() {
  const room_wire::Room room = room_wire::Enter("ABCDEFGHJK"), other = room_wire::Enter("ABCDEFGHJM");
  room_wire::Post post{Side::kHost, {}, {{0x01020304, 31000}, {0xC0A80105, 31000}}};
  seal::Random(post.session);
  const seal::Bytes sealed = room_wire::ClosePost(room, post);
  const auto read = room_wire::OpenPost(room, Side::kHost, sealed);
  Check(read && read->session == post.session && read->places == post.places, "a room message is read back");
  Check(sealed.size() == room_wire::ClosePost(room, {Side::kGuest, {}, {}}).size(), "every room message has one size");
  Check(!room_wire::OpenPost(room, Side::kGuest, sealed) && !room_wire::OpenPost(other, Side::kHost, sealed),
        "a message of the other side or of another room is refused");
  Check(room.topic != other.topic && room.topic.find("ABCDE") == std::string::npos, "the room's name does not tell the code");
  int let_in = 0;
  for (size_t bit = 0; bit < sealed.size() * 8; ++bit) {
    seal::Bytes bad = sealed;
    bad[bit / 8] ^= uint8_t(1 << bit % 8);
    let_in += room_wire::OpenPost(room, Side::kHost, bad).has_value();
  }
  std::mt19937 random(1);
  for (int i = 0; i < 20000; ++i) let_in += room_wire::OpenPost(room, Side::kHost, Noise(random, random() % 200)).has_value();
  Check(!let_in, "changed room messages and 20000 of pure noise are refused");
}

void TestChannel() {
  const room_wire::Room room = room_wire::Enter("ABCDEFGHJK");
  room_wire::SessionId a{}, b{}, c{};
  seal::Random(a), seal::Random(b), seal::Random(c);
  room_wire::Channel host(room, Side::kHost, a, b), guest(room, Side::kGuest, a, b), stranger(room, Side::kGuest, a, c);
  const seal::Bytes hello = {1, 2, 3};
  const seal::Bytes first = host.Close(hello);
  Check(guest.Open(first) == hello, "a direct packet is read");
  Check(!guest.Open(first), "the same packet again is refused");
  Check(!host.Open(host.Close(hello)), "its own packet sent back is refused");
  Check(!stranger.Open(host.Close(hello)) && !host.Open(stranger.Close(hello)), "another session's packet is refused");
  std::vector<seal::Bytes> later;
  for (int i = 0; i < 600; ++i) later.push_back(host.Close(hello));
  std::vector<bool> read(later.size());
  for (size_t i = 0; i < later.size(); i += 2) read[i] = guest.Open(later[i]).has_value();
  const bool in_order = std::count(read.begin(), read.end(), true) == 300;
  int twice = 0, late = 0, too_old = 0;
  for (size_t i = 0; i < later.size(); ++i) {
    const bool taken = guest.Open(later[i]).has_value();
    twice += taken && read[i];
    late += taken && !read[i] && i >= 350;
    too_old += taken && !read[i] && i < 340;
  }
  Check(in_order && !twice && late == 125 && !too_old, "late packets are read once, too old ones are refused");
  std::mt19937 random(2);
  int let_in = 0;
  for (int i = 0; i < 20000; ++i) let_in += guest.Open(Noise(random, random() % 1400)).has_value();
  const seal::Bytes next = host.Close(hello);
  for (size_t bit = 0; bit < next.size() * 8; ++bit) {
    seal::Bytes bad = next;
    bad[bit / 8] ^= uint8_t(1 << bit % 8);
    let_in += guest.Open(bad).has_value();
  }
  Check(!let_in && guest.Open(next) == hello, "noise and changed packets are refused, the true one still comes through");
}

seal::Bytes Game(uint16_t from, uint16_t to, uint16_t inside, size_t size) {
  seal::Bytes out = {'G', 'T', 'P', 'D', uint8_t(from >> 8), uint8_t(from), uint8_t(to >> 8), uint8_t(to),
                     uint8_t(inside >> 8), uint8_t(inside)};
  out.resize(GamePacket::kHeader + size);
  return out;
}

void TestGamePacket() {
  const auto open = [](uint16_t port) { return port == 1000 || port == 17185; };
  const auto good = [&](const seal::Bytes& in) { return ReadGamePacket(in, open).has_value(); };
  Check(good(Game(1000, 1000, 98, 100)) && good(Game(1000, 1000, 60, 100)) && good(Game(1000, 1000, 0, 2)) &&
            good(Game(1000, 1000, 1024, 1026)) && good(Game(17185, 17185, 9999, 100)),
        "the game's own packets are let in");
  Check(!good(Game(1000, 1000, 99, 100)) && !good(Game(1000, 1000, 65535, 1026)),
        "a packet that promises more data than it has is refused");
  Check(!good(Game(1000, 1000, 0, 1027)) && !good(Game(1000, 1000, 0, 0)) && !good({}), "too long and empty packets are refused");
  Check(!good(Game(1000, 53, 98, 100)) && !good(Game(3074, 1000, 98, 100)), "a port the game has not opened is refused");
  std::mt19937 random(4);
  int let_in = 0;
  for (int i = 0; i < 200000; ++i) let_in += good(Noise(random, random() % 1200));
  Check(!let_in, "200000 packets of noise are refused");
  Allowance allowance(600, 300);
  const auto start = Clock::now();
  int taken = 0;
  for (int ms = 0; ms < 10000; ++ms)
    for (int i = 0; i < 20; ++i) taken += allowance.Spend(start + std::chrono::milliseconds(ms));
  Check(taken >= 6000 && taken <= 6400, "a flood of 200000 packets in 10 s: about 6300 get through");
}

net::Fd Bound(int type, uint16_t& port) {
  const net::Fd fd = socket(AF_INET, type, 0);
  sockaddr_in here = net::Address(kHere, 0);
  bind(fd, reinterpret_cast<sockaddr*>(&here), sizeof(here));
  socklen_t size = sizeof(here);
  getsockname(fd, reinterpret_cast<sockaddr*>(&here), &size);
  port = ntohs(here.sin_port);
  return fd;
}

class FakeStun {
 public:
  FakeStun() : fd_(Bound(SOCK_DGRAM, port_)), thread_([this] { Serve(); }) {}
  ~FakeStun() { stop_ = true, thread_.join(), close(fd_); }
  std::string Name() const { return "127.0.0.1:" + std::to_string(port_); }

 private:
  void Serve() {
    while (!stop_) {
      if (!net::PollFd(fd_, POLLIN, 20)) continue;
      uint8_t ask[64];
      sockaddr_in from{};
      socklen_t size = sizeof(from);
      if (recvfrom(fd_, ask, sizeof(ask), 0, reinterpret_cast<sockaddr*>(&from), &size) != 20) continue;
      const uint32_t ip = ntohl(from.sin_addr.s_addr) ^ 0x2112A442;
      const uint16_t port = ntohs(from.sin_port) ^ 0x2112;
      uint8_t answer[32] = {1, 1, 0, 12};
      std::memcpy(answer + 4, ask + 4, 16);
      const uint8_t mapped[] = {0, 0x20, 0, 8, 0, 1, uint8_t(port >> 8), uint8_t(port), uint8_t(ip >> 24),
                                uint8_t(ip >> 16), uint8_t(ip >> 8), uint8_t(ip)};
      std::memcpy(answer + 20, mapped, sizeof(mapped));
      sendto(fd_, answer, sizeof(answer), 0, reinterpret_cast<sockaddr*>(&from), size);
    }
  }

  uint16_t port_ = 0;
  net::Fd fd_;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

class FakeBroker {
 public:
  FakeBroker() : fd_(Bound(SOCK_STREAM, port_)) {
    listen(fd_, 8);
    thread_ = std::thread([this] { Serve(); });
  }
  ~FakeBroker() { stop_ = true, thread_.join(), close(fd_); }
  std::string Name() const { return "127.0.0.1:" + std::to_string(port_); }
  int Published() {
    std::lock_guard lock(mutex_);
    return published_;
  }
  int Kept() {
    std::lock_guard lock(mutex_);
    return kept_;
  }
  std::string Seen() {
    std::lock_guard lock(mutex_);
    return seen_;
  }
  int Guests() {
    std::lock_guard lock(mutex_);
    return int(clients_.size());
  }
  int Came() {
    std::lock_guard lock(mutex_);
    return came_;
  }

 private:
  struct Client {
    net::Fd fd;
    seal::Bytes in;
    std::set<std::string> wants;
  };

  void Give(const std::string& topic, const seal::Bytes& data) {
    ++published_;
    const auto packet = mqtt::Publish(topic, data.data(), data.size(), false);
    for (Client& client : clients_)
      if (client.wants.contains(topic)) send(client.fd, packet.data(), packet.size(), 0);
  }

  void Handle(Client& client, const mqtt::Parsed& packet) {
    const auto text = [&](size_t& at) {
      const size_t size = size_t(packet.body[at]) << 8 | packet.body[at + 1];
      std::string out(reinterpret_cast<const char*>(packet.body + at + 2), size);
      at += 2 + size;
      return out;
    };
    if (packet.type == mqtt::kConnect) {
      kept_ += (packet.body[7] & 4) != 0;
      const uint8_t welcome[] = {mqtt::kConnack << 4, 2, 0, 0};
      send(client.fd, welcome, sizeof(welcome), 0);
    } else if (packet.type == mqtt::kSubscribe) {
      size_t at = 2;
      client.wants.insert(text(at));
      const uint8_t done[] = {mqtt::kSuback << 4, 3, packet.body[0], packet.body[1], 0};
      send(client.fd, done, sizeof(done), 0);
    } else if (packet.type == mqtt::kPingreq) {
      const uint8_t here[] = {mqtt::kPingresp << 4, 0};
      send(client.fd, here, sizeof(here), 0);
    } else if (packet.type == mqtt::kPublish) {
      std::string_view topic;
      const uint8_t* data = nullptr;
      size_t size = 0;
      if (mqtt::ReadPublish(packet, topic, data, size)) Give(std::string(topic), {data, data + size});
      kept_ += packet.flags & 1;
    }
  }

  void Serve() {
    while (!stop_) {
      std::vector<pollfd> polls = {{fd_, POLLIN, 0}};
      {
        std::lock_guard lock(mutex_);
        for (const Client& client : clients_) polls.push_back({client.fd, POLLIN, 0});
      }
      poll(polls.data(), nfds_t(polls.size()), 20);
      std::lock_guard lock(mutex_);
      if (polls[0].revents) clients_.push_back({accept(fd_, nullptr, nullptr), {}, {}}), ++came_;
      size_t index = 1;
      for (auto it = clients_.begin(); it != clients_.end() && index < polls.size(); ++index) {
        if (!polls[index].revents) {
          ++it;
          continue;
        }
        uint8_t part[2048];
        const ssize_t size = recv(it->fd, part, sizeof(part), 0);
        if (size > 0) {
          seen_.append(reinterpret_cast<const char*>(part), size_t(size));
          it->in.insert(it->in.end(), part, part + size);
          mqtt::Parsed packet;
          for (long taken; (taken = mqtt::Parse(it->in.data(), it->in.size(), packet)) > 0;) {
            Handle(*it, packet);
            it->in.erase(it->in.begin(), it->in.begin() + taken);
          }
          ++it;
          continue;
        }
        close(it->fd);
        it = clients_.erase(it);
      }
    }
  }

  uint16_t port_ = 0;
  net::Fd fd_;
  std::mutex mutex_;
  std::list<Client> clients_;
  int published_ = 0, kept_ = 0, came_ = 0;
  std::string seen_;
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

class Console {
 public:
  Console(Side side, const std::string& code, const Meeting::Servers& servers) : fd_(Bound(SOCK_DGRAM, port_)) {
    meeting_ = std::make_unique<Meeting>(side, code, std::vector<Place>{{kHere, port_}}, servers,
                                         [this](const Place& to, seal::View data) { Throw(to, data); });
    thread_ = std::thread([this] { Run(); });
  }
  ~Console() { Leave(), close(fd_); }
  void Leave() {
    stop_ = true;
    if (thread_.joinable()) thread_.join();
    meeting_.reset();
  }
  Meeting* operator->() { return meeting_.get(); }
  Place Here() const { return {kHere, port_}; }
  int Heard() const { return heard_; }
  int Wrong() const { return wrong_; }
  void Throw(const Place& to, seal::View data) {
    const sockaddr_in address = net::Address(to.ip, to.port);
    sendto(fd_, data.data(), data.size(), 0, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
  }

 private:
  void Run() {
    uint8_t in[2048];
    while (!stop_) {
      meeting_->Tick();
      while (net::PollFd(fd_, POLLIN, 5)) {
        sockaddr_in from{};
        socklen_t size = sizeof(from);
        const ssize_t got = recvfrom(fd_, in, sizeof(in), 0, reinterpret_cast<sockaddr*>(&from), &size);
        if (got < 0) break;
        const auto packet = meeting_->Take({ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)}, {in, size_t(got)});
        if (packet) (packet->data == seal::Bytes{'g', 't', 'a'} ? heard_ : wrong_)++;
        if (stop_) break;
      }
    }
  }

  uint16_t port_ = 0;
  net::Fd fd_;
  std::unique_ptr<Meeting> meeting_;
  std::atomic<bool> stop_{false};
  std::atomic<int> heard_{0}, wrong_{0};
  std::thread thread_;
};

template <class Fn>
bool Within(Clock::duration time, const Fn& fn) {
  for (const auto end = Clock::now() + time; Clock::now() < end; std::this_thread::sleep_for(5ms))
    if (fn()) return true;
  return fn();
}

void TestMeeting() {
  FakeStun stun1, stun2;
  FakeBroker broker1, broker2;
  const Meeting::Servers servers{{stun1.Name(), stun2.Name()}, {broker1.Name(), broker2.Name()}, true};
  const std::string code = room_code::Make();
  Console host(Side::kHost, code, servers);
  Check(Within(5s, [&] { return host->RoomOpen() && broker1.Guests() == 1 && broker2.Guests() == 1; }),
        "the host waits on both meeting places");
  std::this_thread::sleep_for(3s);
  Check(!broker1.Published() && !broker2.Published(), "while nobody has come, the host posts nothing");
  Console wrong(Side::kGuest, room_code::Make(), servers);
  Check(Within(4s, [&] { return broker1.Published() >= 1; }) && !host->FriendHere(), "a guest with another code does not reach the host");
  Console guest(Side::kGuest, code, servers);
  Check(Within(5s, [&] { return host->Linked() && guest->Linked(); }), "the friend with the code is linked directly");
  Check(!wrong->Linked(), "the guest with another code is not");
  for (int i = 0; i < 200; ++i) host->SayToAll(seal::Of("gta")), guest->SayToAll(seal::Of("gta"));
  Check(Within(2s, [&] { return host.Heard() == 200 && guest.Heard() == 200; }), "200 packets each way, all arrive");
  Check(Within(6s, [&] { return !host->RoomLeft() && guest->RoomLeft() && broker1.Guests() == 2 && broker2.Guests() == 2; }) &&
            !broker1.Kept() && !broker2.Kept(),
        "after the link the guest leaves the room, the host waits for others, and nothing was left to be kept there");
  Check(broker1.Seen().find(code) == std::string::npos && broker1.Seen().find("127.0.0.1") == std::string::npos &&
            broker1.Seen().find(std::string("\x7f\0\0\1", 4)) == std::string::npos,
        "the meeting place saw neither the code nor an address");
  std::mt19937 random(3);
  const int before = host.Heard();
  for (int i = 0; i < 3000; ++i) wrong.Throw(host.Here(), Noise(random, random() % 1400));
  std::this_thread::sleep_for(1500ms);
  for (int i = 0; i < 50; ++i) guest->SayToAll(seal::Of("gta")), host->SayToAll(seal::Of("gta"));
  Check(Within(2s, [&] { return host.Heard() == before + 50 && guest.Heard() == 250; }) && !host.Wrong() && !guest.Wrong(),
        "a stranger's 3000 packets change nothing: the friends still talk");
}

void TestTwoTries() {
  FakeStun stun;
  FakeBroker broker;
  const std::string code = room_code::Make();
  const Meeting::Servers servers{{stun.Name()}, {broker.Name()}, true};
  auto guest = std::make_unique<Console>(Side::kGuest, code, servers);
  std::this_thread::sleep_for(3s);
  Console host(Side::kHost, code, servers);
  Check(Within(5s, [&] { return host->Linked() && (*guest)->Linked(); }), "a guest who came before the host is linked too");
}

void TestNobodyAnswers() {
  uint16_t dead_port = 0;
  close(Bound(SOCK_STREAM, dead_port));
  const std::string dead = "127.0.0.1:" + std::to_string(dead_port);
  FakeStun stun;
  Console no_net(Side::kGuest, room_code::Make(), {{dead}, {dead}, true});
  Console no_place(Side::kGuest, room_code::Make(), {{stun.Name()}, {dead}, true});
  Check(Within(17s, [&] { return no_net->Why() == Trouble::kNoNetwork; }), "no servers at all: \"no network\" within 17 s");
  Check(Within(2s, [&] { return no_place->Why() == Trouble::kNoMeeting; }), "no meeting place: it says so");
}

void TestStrangePlaces() {
  FakeStun stun;
  FakeBroker broker;
  const std::string code = room_code::Make();
  Meeting::Servers servers{{stun.Name()}, {broker.Name()}, false};
  Console host(Side::kHost, code, servers), guest(Side::kGuest, code, servers);
  std::this_thread::sleep_for(6s);
  Check(!host->Linked() && !guest->Linked(), "addresses that no friend can have (127.0.0.1) are never knocked at");
}

enum class Router { kOnePort, kPortPerFriend, kOpen };

class World {
 public:
  using Take = std::function<void(const Place&, const seal::Bytes&)>;

  void Settle(const Place& console, uint32_t outside, Router router, Take take) {
    std::lock_guard lock(mutex_);
    homes_[outside].router = router;
    consoles_[console] = {outside, std::move(take)};
  }

  void Leave(const Place& console) {
    std::lock_guard lock(mutex_);
    consoles_.erase(console);
  }

  void Cut(bool cut) { cut_ = cut; }
  void Lose(int percent) { lost_percent_ = percent; }
  void CutOff(const Place& console, bool cut) {
    std::lock_guard lock(mutex_);
    if (cut) cut_off_.insert(console);
    else cut_off_.erase(console);
  }

  void OpenPort(const Place& console, uint16_t port) {
    std::lock_guard lock(mutex_);
    Home& home = homes_.at(consoles_.at(console).outside);
    home.inside[port] = console;
    home.opened = port;
  }

  void Carry(const Place& from, const Place& to, seal::View data) {
    if (cut_) return;
    std::lock_guard lock(mutex_);
    if (int(random_() % 100) < lost_percent_ || cut_off_.contains(from)) return;
    const uint32_t outside = consoles_.at(from).outside;
    if (const auto near = consoles_.find(to); near != consoles_.end()) {
      if (near->second.outside == outside) near->second.take(from, {data.begin(), data.end()});
      return;
    }
    Home& home = homes_.at(outside);
    const auto way = std::pair{from, home.router == Router::kPortPerFriend ? to : Place{}};
    if (!home.ports.contains(way)) home.ports[way] = home.next_port += 7;
    const uint16_t port = home.came_in.contains({from, to}) ? home.opened : home.ports[way];
    home.inside[port] = from;
    home.spoken[port].insert(to);
    if (to == kStun1 || to == kStun2) return Tell(from, to, {outside, port}, data);
    if (to.ip == outside || !homes_.contains(to.ip)) return;
    Home& theirs = homes_.at(to.ip);
    const auto console = theirs.inside.find(to.port);
    if (console == theirs.inside.end() || !consoles_.contains(console->second)) return;
    if (to.port == theirs.opened)
      theirs.came_in.insert({console->second, {outside, port}});
    else if (theirs.router != Router::kOpen && !theirs.spoken.at(to.port).contains({outside, port}))
      return;
    if (!cut_off_.contains(console->second)) consoles_.at(console->second).take({outside, port}, {data.begin(), data.end()});
  }

  static constexpr Place kStun1{0x08080101, 3478}, kStun2{0x08080202, 3478};

 private:
  struct Home {
    Router router = Router::kOnePort;
    uint16_t next_port = 40000;
    std::map<std::pair<Place, Place>, uint16_t> ports;
    std::map<uint16_t, Place> inside;
    std::map<uint16_t, std::set<Place>> spoken;
    uint16_t opened = 0;
    std::set<std::pair<Place, Place>> came_in;
  };
  struct Resident {
    uint32_t outside = 0;
    Take take;
  };

  void Tell(const Place& console, const Place& server, const Place& seen, seal::View ask) {
    const uint32_t ip = seen.ip ^ 0x2112A442;
    const uint16_t port = seen.port ^ 0x2112;
    seal::Bytes answer = {1, 1, 0, 12};
    answer.insert(answer.end(), ask.begin() + 4, ask.end());
    for (const uint8_t byte : {0, 0x20, 0, 8, 0, 1, port >> 8, port & 255}) answer.push_back(byte);
    for (int shift = 24; shift >= 0; shift -= 8) answer.push_back(uint8_t(ip >> shift));
    consoles_.at(console).take(server, answer);
  }

  std::atomic<bool> cut_{false};
  std::atomic<int> lost_percent_{0};
  std::minstd_rand random_{7};
  std::mutex mutex_;
  std::set<Place> cut_off_;
  std::map<Place, Resident> consoles_;
  std::map<uint32_t, Home> homes_;
};

class HomeConsole {
 public:
  HomeConsole(World& world, Side side, const std::string& code, const Place& here, uint32_t outside, Router router,
              const std::string& broker)
      : world_(world), here_(here) {
    world.Settle(here, outside, router, [this](const Place& from, const seal::Bytes& data) {
      std::lock_guard lock(mutex_);
      letters_.emplace_back(from, data);
    });
    meeting_ = std::make_unique<Meeting>(side, code, std::vector<Place>{here},
                                         Meeting::Servers{{"8.8.1.1:3478", "8.8.2.2:3478"}, {broker}},
                                         [&world, here](const Place& to, seal::View data) { world.Carry(here, to, data); });
    thread_ = std::thread([this] { Run(); });
  }
  ~HomeConsole() { stop_ = true, thread_.join(), world_.Leave(here_); }
  Meeting* operator->() { return meeting_.get(); }
  int Heard() const { return heard_; }
  int HeardFrom(const HomeConsole& other) {
    std::lock_guard lock(mutex_);
    return heard_from_[other.meeting_->Me()];
  }
  bool Knows(const HomeConsole& other) const { return std::ranges::contains(meeting_->Friends(), other.meeting_->Me()); }
  bool DirectTo(const HomeConsole& other) const { return meeting_->Direct(other.meeting_->Me()); }
  bool HostIs(const HomeConsole& other) const { return meeting_->RoomHost() == other.meeting_->Me(); }
  void SayTo(const HomeConsole& other) { meeting_->Say(other.meeting_->Me(), seal::Of("gta")); }

 private:
  std::optional<std::pair<Place, seal::Bytes>> Next() {
    std::lock_guard lock(mutex_);
    if (letters_.empty()) return std::nullopt;
    auto letter = std::move(letters_.front());
    letters_.pop_front();
    return letter;
  }
  void Run() {
    for (; !stop_; std::this_thread::sleep_for(5ms)) {
      meeting_->Tick();
      while (const auto letter = Next()) {
        const auto word = meeting_->Take(letter->first, letter->second);
        if (!word) continue;
        ++heard_;
        std::lock_guard lock(mutex_);
        ++heard_from_[word->from];
      }
    }
  }

  World& world_;
  const Place here_;
  std::mutex mutex_;
  std::deque<std::pair<Place, seal::Bytes>> letters_;
  std::map<Meeting::Member, int> heard_from_;
  std::unique_ptr<Meeting> meeting_;
  std::atomic<bool> stop_{false};
  std::atomic<int> heard_{0};
  std::thread thread_;
};

void TestTwoHomes() {
  constexpr uint32_t kHostWan = 0x5DB8D822, kGuestWan = 0x97650101;
  constexpr Place kHostHere{0xC0A80114, 47000}, kGuestHere{0xC0A80119, 47000};
  struct Pair {
    Router host, guest;
    uint32_t guest_outside;
    bool linked;
    const char* what;
    bool opens_port = false;
    Trouble host_says = Trouble::kNoRoute, guest_says = Trouble::kNoRoute;
  };
  const Pair pairs[] = {
      {Router::kOnePort, Router::kOnePort, kGuestWan, true, "two homes with ordinary routers: linked"},
      {Router::kOnePort, Router::kOnePort, kHostWan, true, "two consoles behind one router: linked"},
      {Router::kOpen, Router::kPortPerFriend, kGuestWan, true, "the host's router is open, the guest is on a mobile network: linked"},
      {Router::kPortPerFriend, Router::kOpen, kGuestWan, true, "the other way round: linked"},
      {Router::kOnePort, Router::kPortPerFriend, kGuestWan, false, "an ordinary router and a mobile network that gives a port per friend: each is told whose network it is", false,
       Trouble::kFriendNetwork, Trouble::kMyNetwork},
      {Router::kOnePort, Router::kPortPerFriend, kGuestWan, true, "the same two, but the host's router has opened a port: linked", true},
      {Router::kPortPerFriend, Router::kPortPerFriend, kGuestWan, false, "two such mobile networks: \"no route\""},
  };
  FakeBroker broker;
  struct Try {
    World world;
    std::unique_ptr<HomeConsole> host, guest;
  };
  std::list<Try> tries;
  for (const Pair& pair : pairs) {
    const std::string code = room_code::Make();
    Try& now = tries.emplace_back();
    now.host = std::make_unique<HomeConsole>(now.world, Side::kHost, code, kHostHere, kHostWan, pair.host, broker.Name());
    if (pair.opens_port) now.world.OpenPort(kHostHere, 31000), (*now.host)->RouterOpened(31000);
    now.guest = std::make_unique<HomeConsole>(now.world, Side::kGuest, code, kGuestHere, pair.guest_outside, pair.guest, broker.Name());
  }
  auto now = tries.begin();
  for (const Pair& pair : pairs) {
    HomeConsole &host = *now->host, &guest = *now->guest;
    ++now;
    if (!pair.linked) {
      Check(Within(40s, [&] { return host->Why() == pair.host_says && guest->Why() == pair.guest_says; }), pair.what);
      continue;
    }
    const bool linked = Within(10s, [&] { return host->Linked() && guest->Linked(); });
    for (int i = 0; i < 50; ++i) host->SayToAll(seal::Of("gta")), guest->SayToAll(seal::Of("gta"));
    Check(linked && Within(2s, [&] { return host.Heard() == 50 && guest.Heard() == 50; }), pair.what);
  }
}

void TestTraffic() {
  World world;
  FakeBroker broker;
  const std::string code = room_code::Make();
  HomeConsole host(world, Side::kHost, code, {0xC0A80114, 47000}, 0x5DB8D822, Router::kOnePort, broker.Name());
  HomeConsole guest(world, Side::kGuest, code, {0xC0A80119, 47000}, 0x97650101, Router::kOnePort, broker.Name());
  Check(Within(10s, [&] { return host->Linked() && guest->Linked(); }), "two friends are linked");
  std::this_thread::sleep_for(500ms);
  host->TakeTraffic();
  const auto talk = [&] {
    for (int i = 0; i < 400; ++i, std::this_thread::sleep_for(5ms)) guest->SayToAll(seal::Of("gta"));
    std::this_thread::sleep_for(200ms);
    return host->TakeTraffic();
  };
  const Meeting::Traffic clean = talk();
  Check(clean.came >= 400 && !clean.lost && clean.delay && *clean.delay < 100ms, "a good line: every packet is counted, none lost, the delay is known");
  world.Lose(20);
  const Meeting::Traffic poor = talk();
  const double share = 100.0 * double(poor.lost) / double(poor.lost + poor.came);
  Check(share > 12 && share < 28, "a line that loses every fifth packet: about 20 % counted as lost");
  Check(host->Linked() && guest->Linked(), "and the friends stay linked");
}

void TestLostFriend() {
  World world;
  FakeBroker broker;
  const std::string code = room_code::Make();
  HomeConsole host(world, Side::kHost, code, {0xC0A80114, 47000}, 0x5DB8D822, Router::kOnePort, broker.Name());
  const auto come = [&] {
    return std::make_unique<HomeConsole>(world, Side::kGuest, code, Place{0xC0A80119, 47000}, 0x97650101, Router::kOnePort, broker.Name());
  };
  auto guest = come();
  Check(Within(10s, [&] { return (*guest)->RoomLeft(); }) && host->Linked() && !host->RoomLeft(), "two friends are linked, the guest is out of the room");
  world.Cut(true);
  Check(Within(20s, [&] { return !host->Linked() && !(*guest)->Linked(); }), "the line is cut: both notice within 20 s");
  world.Cut(false);
  Check(Within(15s, [&] { return host->Linked() && (*guest)->Linked(); }), "the line is back: they meet again with the same code");
  Check(Within(8s, [&] { return (*guest)->RoomLeft() && broker.Guests() == 1; }), "and the guest leaves the room again");
  guest.reset();
  Check(Within(20s, [&] { return !host->Linked() && host->RoomOpen(); }), "the friend's game is closed: the host waits in the room again");
  guest = come();
  Check(Within(15s, [&] { return host->Linked() && (*guest)->Linked(); }), "the friend starts anew and comes in with the same code");
}

struct Party {
  World world;
  FakeBroker broker;
  const std::string code = room_code::Make();

  static constexpr Place Here(uint32_t home) { return {0xC0A80100 + home, 47000}; }

  std::unique_ptr<HomeConsole> Come(Side side, uint32_t home, Router router) {
    return std::make_unique<HomeConsole>(world, side, code, Here(home), 0x5DB8D800 + home, router, broker.Name());
  }
};

void TestFour() {
  Party party;
  const auto host = party.Come(Side::kHost, 1, Router::kOnePort);
  std::vector<std::unique_ptr<HomeConsole>> all;
  for (uint32_t home = 2; home <= 4; ++home) all.push_back(party.Come(Side::kGuest, home, Router::kOnePort));
  const auto everybody = [&](const auto& good) {
    std::vector<HomeConsole*> list = {host.get()};
    for (const auto& guest : all) list.push_back(guest.get());
    for (HomeConsole* one : list)
      for (HomeConsole* other : list)
        if (one != other && !good(*one, *other)) return false;
    return true;
  };
  Check(Within(15s, [&] { return everybody([](auto& one, auto& other) { return one.DirectTo(other); }); }), "four friends: everybody is linked to everybody directly");
  everybody([](auto& one, auto& other) {
    for (int i = 0; i < 20; ++i) one.SayTo(other);
    return true;
  });
  Check(Within(3s, [&] { return everybody([](auto& one, auto& other) { return one.HeardFrom(other) == 20; }); }), "each word comes to the one it was for, from the one who said it");
  Check(Within(8s, [&] { return (*host)->RoomLeft() && party.broker.Guests() == 0; }), "the party is full: the host leaves the room too");
  const auto fifth = party.Come(Side::kGuest, 5, Router::kOnePort);
  std::this_thread::sleep_for(4s);
  Check(!(*fifth)->FriendHere(), "a fifth one finds nobody");
  all.pop_back();
  Check(Within(35s, [&] { return (*fifth)->Linked() && fifth->Knows(*all[0]) && all[0]->Knows(*fifth); }), "one leaves: the next one comes in and meets everybody");
}

void TestThroughHost() {
  Party party;
  const auto host = party.Come(Side::kHost, 1, Router::kOpen);
  const auto one = party.Come(Side::kGuest, 2, Router::kPortPerFriend), two = party.Come(Side::kGuest, 3, Router::kPortPerFriend);
  Check(Within(20s, [&] { return one->Knows(*two) && two->Knows(*one); }) && !one->DirectTo(*two), "two guests whose routers do not let them through meet through the host");
  std::this_thread::sleep_for(500ms);
  for (int i = 0; i < 40; ++i) one->SayTo(*two), two->SayTo(*one);
  Check(Within(3s, [&] { return one->HeardFrom(*two) == 40 && two->HeardFrom(*one) == 40; }) && !host->Heard(), "their words come through, and the host does not hear them");
  for (int i = 0; i < 3000; ++i) one->SayTo(*two);
  std::this_thread::sleep_for(1s);
  Check(two->HeardFrom(*one) < 700, "a flood through the host is held back");
  host->SayTo(*two);
  Check(Within(5s, [&] { return two->HeardFrom(*host) == 1; }), "and the host's own words still come");
}

void TestNewHost() {
  Party party;
  const auto first = party.Come(Side::kHost, 1, Router::kOnePort);
  const auto one = party.Come(Side::kGuest, 2, Router::kOnePort), two = party.Come(Side::kGuest, 3, Router::kOnePort);
  Check(Within(15s, [&] { return one->DirectTo(*two) && two->DirectTo(*one) && one->HostIs(*first); }), "a host and two guests");
  party.world.CutOff(Party::Here(1), true);
  Check(Within(20s, [&] { return !one->Knows(*first) && !two->Knows(*first) && !first->Knows(*one); }) && one->Knows(*two), "the host is gone, the guests are still together");
  (*one)->TakeTheRoom();
  Check(Within(5s, [&] { return two->HostIs(*one) && (*one)->Hosting() && !(*two)->Hosting(); }), "one of them takes the room, the other knows");
  const auto late = party.Come(Side::kGuest, 4, Router::kOnePort);
  Check(Within(15s, [&] { return late->HostIs(*one) && late->Knows(*two) && two->Knows(*late); }), "a late friend comes in with the same code");
}

void TestOldHostComesBack() {
  Party party;
  const auto first = party.Come(Side::kHost, 1, Router::kOnePort), one = party.Come(Side::kGuest, 2, Router::kOnePort);
  Check(Within(15s, [&] { return first->DirectTo(*one) && one->DirectTo(*first); }), "a host and a guest");
  party.world.CutOff(Party::Here(1), true);
  Check(Within(20s, [&] { return !one->Knows(*first) && !first->Knows(*one); }), "the line of the host is cut");
  (*one)->TakeTheRoom();
  party.world.CutOff(Party::Here(1), false);
  Check(Within(20s, [&] { return first->HostIs(*one) && one->HostIs(*one) && first->DirectTo(*one) && !(*first)->Hosting(); }), "the old host comes back as a guest: one room, one host");
  const auto again = party.Come(Side::kGuest, 3, Router::kOnePort);
  Check(Within(20s, [&] { return again->HostIs(*one) && again->Knows(*first) && first->Knows(*again); }), "and the next friend meets them both");
}

void TestHostGoesForGood() {
  Party party;
  auto first = party.Come(Side::kHost, 1, Router::kOnePort);
  const auto one = party.Come(Side::kGuest, 2, Router::kOnePort), two = party.Come(Side::kGuest, 3, Router::kOnePort);
  Check(Within(15s, [&] { return one->DirectTo(*two) && two->DirectTo(*one) && one->HostIs(*first) && two->HostIs(*first); }), "a host and two guests, once more");
  first.reset();
  Check(Within(45s, [&] { return (*one)->Hosting() != (*two)->Hosting() && one->HostIs((*one)->Hosting() ? *one : *two) && two->HostIs((*one)->Hosting() ? *one : *two); }),
        "the host goes for good: one of the guests, and only one, takes the room by itself");
  const auto late = party.Come(Side::kGuest, 4, Router::kOnePort);
  Check(Within(15s, [&] { return late->Knows(*one) && late->Knows(*two); }), "and a late friend still comes in with the same code");
}

void TestTwoTakeAtOnce() {
  Party party;
  auto first = party.Come(Side::kHost, 1, Router::kOnePort);
  const auto one = party.Come(Side::kGuest, 2, Router::kOnePort), two = party.Come(Side::kGuest, 3, Router::kOnePort);
  Check(Within(15s, [&] { return one->DirectTo(*two) && two->DirectTo(*one); }), "two guests linked to each other");
  party.world.CutOff(Party::Here(1), true);
  Check(Within(20s, [&] { return !one->Knows(*first) && !two->Knows(*first); }), "their host is off the line");
  (*one)->TakeTheRoom(), (*two)->TakeTheRoom();
  const auto one_host = [&] { return (*one)->Hosting() != (*two)->Hosting() && one->HostIs((*one)->Hosting() ? *one : *two) && two->HostIs((*one)->Hosting() ? *one : *two); };
  Check(Within(8s, one_host), "both take the room in the same moment: within 8 s only one keeps it");
  party.world.CutOff(Party::Here(1), false);
  Check(Within(25s, [&] { return !(*first)->Hosting() && first->HostIs((*one)->Hosting() ? *one : *two) && first->Knows(*one) && first->Knows(*two); }) && one_host(),
        "the old host comes back as a guest and not as a second host");
}

void TestTwoRoomsMeet() {
  Party party;
  auto first = party.Come(Side::kHost, 1, Router::kOnePort);
  const auto one = party.Come(Side::kGuest, 2, Router::kOnePort), two = party.Come(Side::kGuest, 3, Router::kOnePort);
  Check(Within(15s, [&] { return one->DirectTo(*two) && two->DirectTo(*one); }), "two guests linked again");
  party.world.Cut(true);
  first.reset();
  Check(Within(60s, [&] { return (*one)->Hosting() && (*two)->Hosting(); }), "everybody is off the line: each of the two keeps a room of its own");
  party.world.Cut(false);
  Check(Within(35s, [&] { return (*one)->Hosting() != (*two)->Hosting() && one->Knows(*two) && two->Knows(*one); }), "the line is back: they are in one room with one host");
}

void TestGuestAway() {
  Party party;
  const auto host = party.Come(Side::kHost, 1, Router::kOnePort);
  const auto one = party.Come(Side::kGuest, 2, Router::kOnePort), two = party.Come(Side::kGuest, 3, Router::kOnePort);
  Check(Within(15s, [&] { return one->DirectTo(*two) && one->HostIs(*host) && two->HostIs(*host); }), "and once more");
  party.world.CutOff(Party::Here(3), true);
  Check(Within(50s, [&] { return (*two)->Hosting() && !host->Knows(*two); }), "a guest is away for so long that it keeps an empty room");
  party.world.CutOff(Party::Here(3), false);
  Check(Within(35s, [&] { return two->HostIs(*host) && two->Knows(*one) && host->Knows(*two) && (*host)->Hosting(); }), "back on the line, it joins those who stayed together");
}

class LongWait {
 public:
  void Finish() {
    Within(85s - (Clock::now() - started_), [] { return false; });
    Check(broker_.Came() == 2 && broker_.Guests() == 2, "a host and a guest alone for 85 s stay in their rooms and do not come in twice");
    const auto after = std::chrono::duration_cast<std::chrono::seconds>(Clock::now() - started_).count() - 60;
    Check(broker_.Published() >= 25 && broker_.Published() <= 33 + after / 15, "a guest who waits long speaks seldom");
  }

 private:
  FakeStun stun_;
  FakeBroker broker_;
  Clock::time_point started_ = Clock::now();
  Console host_{Side::kHost, room_code::Make(), {{stun_.Name()}, {broker_.Name()}, true}};
  Console guest_{Side::kGuest, room_code::Make(), {{stun_.Name()}, {broker_.Name()}, true}};
};

class FakeRouter {
 public:
  enum class Mood { kFine, kOnlyForever, kRefuses, kElsewhere };

  explicit FakeRouter(Mood mood) : mood_(mood), search_(Bound(SOCK_DGRAM, search_port_)), door_(Bound(SOCK_STREAM, door_port_)) {
    listen(door_, 8);
    thread_ = std::thread([this] { Serve(); });
  }
  ~FakeRouter() { stop_ = true, thread_.join(), close(search_), close(door_); }
  RouterPort::Search Search(std::chrono::seconds lease = 120s) const { return {kHere, search_port_, lease}; }
  std::map<int, int> Ports() const {
    std::lock_guard lock(mutex_);
    return Clock::now() < closes_ ? ports_ : std::map<int, int>();
  }
  int Asked() const { return asked_; }

 private:
  static int Number(const std::string& text, const std::string& name) {
    const size_t at = text.find("<" + name + ">");
    return at == std::string::npos ? -1 : std::atoi(text.c_str() + at + name.size() + 2);
  }

  std::string Page() const {
    return "<root><device><serviceList><service><serviceType>urn:schemas-upnp-org:service:Layer3Forwarding:1</serviceType>"
           "<controlURL>/wrong</controlURL></service><service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1"
           "</serviceType><controlURL>" + std::string(mood_ == Mood::kElsewhere ? "http://203.0.113.9:80" : "") +
           "/control</controlURL></service></serviceList></device></root>";
  }

  std::pair<int, std::string> Reply(const std::string& ask) {
    if (ask.starts_with("GET /about ")) return {200, Page()};
    if (!ask.starts_with("POST /control ")) return {404, ""};
    if (ask.find("#GetExternalIPAddress") != std::string::npos)
      return {200, "<NewExternalIPAddress>93.184.216.34</NewExternalIPAddress>"};
    const int outside = Number(ask, "NewExternalPort"), lease = Number(ask, "NewLeaseDuration");
    if (ask.find("#DeletePortMapping") != std::string::npos) return {ports_.erase(outside) ? 200 : 500, ""};
    if (mood_ == Mood::kRefuses) return {500, "<errorCode>606</errorCode>"};
    if (mood_ == Mood::kOnlyForever && lease != 0) return {500, "<errorCode>725</errorCode>"};
    ports_[outside] = Number(ask, "NewInternalPort");
    closes_ = Clock::now() + std::chrono::seconds(lease);
    return {200, ""};
  }

  void Serve() {
    while (!stop_) {
      if (net::PollFd(search_, POLLIN, 10)) {
        char ask[1024];
        sockaddr_in from{};
        socklen_t size = sizeof(from);
        if (recvfrom(search_, ask, sizeof(ask), 0, reinterpret_cast<sockaddr*>(&from), &size) > 0) {
          const std::string answer = "HTTP/1.1 200 OK\r\nST: upnp:rootdevice\r\nLocation: http://127.0.0.1:" +
                                     std::to_string(door_port_) + "/about\r\n\r\n";
          sendto(search_, answer.data(), answer.size(), 0, reinterpret_cast<sockaddr*>(&from), size);
        }
      }
      if (!net::PollFd(door_, POLLIN, 10)) continue;
      const net::Socket guest(accept(door_, nullptr, nullptr));
      std::string ask;
      for (size_t whole = 1; ask.size() < whole && net::PollFd(guest.get(), POLLIN, 500);) {
        char part[2048];
        const ssize_t got = recv(guest.get(), part, sizeof(part), 0);
        if (got <= 0) break;
        ask.append(part, size_t(got));
        const size_t head = ask.find("\r\n\r\n"), length = ask.find("Content-Length: ");
        whole = head == std::string::npos ? ask.size() + 1 : head + 4 + size_t(std::atoi(ask.c_str() + length + 16));
      }
      std::lock_guard lock(mutex_);
      ++asked_;
      const auto [status, body] = Reply(ask);
      const std::string answer = "HTTP/1.1 " + std::to_string(status) + " X\r\nContent-Length: " + std::to_string(body.size()) +
                                 "\r\n\r\n" + body;
      send(guest.get(), answer.data(), answer.size(), 0);
    }
  }

  const Mood mood_;
  uint16_t search_port_ = 0, door_port_ = 0;
  net::Fd search_, door_;
  mutable std::mutex mutex_;
  std::map<int, int> ports_;
  Clock::time_point closes_{};
  std::atomic<int> asked_{0};
  std::atomic<bool> stop_{false};
  std::thread thread_;
};

void TestRouterPort() {
  using Mood = FakeRouter::Mood;
  const std::map<int, int> wanted = {{31000, 31000}};
  FakeRouter router(Mood::kFine);
  {
    RouterPort port(31000, router.Search(2s));
    Check(Within(4s, [&] { return port.Opened() == 31000; }) && router.Ports() == wanted, "the router opens the port asked for");
    bool stays = true;
    for (int i = 0; i < 50; ++i, std::this_thread::sleep_for(100ms)) stays &= router.Ports() == wanted;
    Check(stays, "a port given for two seconds stays open for five: the console asks again in time");
  }
  Check(router.Ports().empty(), "leaving the game closes the port");
  FakeRouter refuses(Mood::kRefuses), elsewhere(Mood::kElsewhere), forever(Mood::kOnlyForever);
  RouterPort refused(31000, refuses.Search()), astray(31000, elsewhere.Search()), endless(31000, forever.Search());
  Check(Within(4s, [&] { return refuses.Asked() >= 9; }) && !refused.Opened(), "a router that refuses: four ports tried, none open");
  std::this_thread::sleep_for(3s);
  Check(!astray.Opened() && elsewhere.Ports().empty(), "a router that sends to an address outside the home is not followed");
  Check(!endless.Opened() && forever.Ports().empty() && forever.Asked() >= 9, "a router that opens ports only for good is not asked to");
}

void TestRouterWhenNeeded() {
  constexpr uint32_t kHostWan = 0x5DB8D822, kGuestWan = 0x97650101;
  constexpr Place kHostHere{0xC0A80114, 47000}, kGuestHere{0xC0A80119, 47000};
  struct Pair {
    Router host, guest;
    bool needed;
    const char* what;
  };
  for (const Pair& pair : {Pair{Router::kOnePort, Router::kOnePort, false, "friends who hear each other: the router is never asked"},
                           Pair{Router::kOnePort, Router::kPortPerFriend, true, "a guest on a bad mobile network: the host's router opens a port, linked"},
                           Pair{Router::kPortPerFriend, Router::kPortPerFriend, true, "a home router that gives a port per friend but opens one when asked: linked"}}) {
    FakeBroker broker;
    FakeRouter router(FakeRouter::Mood::kFine);
    World world;
    const std::string code = room_code::Make();
    HomeConsole host(world, Side::kHost, code, kHostHere, kHostWan, pair.host, broker.Name());
    HomeConsole guest(world, Side::kGuest, code, kGuestHere, kGuestWan, pair.guest, broker.Name());
    std::unique_ptr<RouterPort> port;
    const auto began = Clock::now();
    Clock::duration asked{};
    const bool linked = Within(pair.needed ? 28s : 12s, [&] {
      if (!port && host->NeedsRouter()) port = std::make_unique<RouterPort>(31000, router.Search()), asked = Clock::now() - began;
      if (const auto opened = port ? port->Opened() : std::nullopt) world.OpenPort(kHostHere, *opened), host->RouterOpened(*opened);
      return pair.needed && host->Linked() && guest->Linked();
    });
    Check(pair.needed ? linked && asked >= 8s : host->Linked() && guest->Linked() && !port && !router.Asked(), pair.what);
  }
}

}  // namespace

namespace {

void TestOnlineTime() {
  using namespace gtav::online::online_time;
  constexpr uint64_t kCircle = 46'080'000, kToday = 1'798'400'000'000, kFar = 303 * 24 * kHour;
  Check(Continued({}, kToday) == kToday, "the first time in the network: the console's own clock");
  Check(Continued({kToday - kFar, kToday}, kToday - kFar + kHour) == kToday + kHour, "a clock that is behind keeps what the friends had");
  Check(Continued({kToday - kFar, kToday}, kToday + kHour) == kToday + kHour, "a clock that was put right is believed");
  Check(Continued({kToday, kToday}, kToday - kFar) == kToday, "a clock that went back does not take the time back");
  Check(WithHost(kToday - kFar, kToday) == kToday, "a guest who is behind goes to the host's time");
  Check(WithHost(kToday + kHour, kToday) == kToday, "a guest who is a little ahead steps back");
  Check(WithHost(kToday + kFar, kToday) == kToday + kFar, "a guest who is far ahead waits for the host");
  Check(WithHost(kToday + 1000, kToday) == kToday + 1000 && WithHost(kToday, kLatest + 1) == kToday, "a second and a wild clock change nothing");
  const uint64_t up = WithFriends(kToday, kToday + kFar, kCircle);
  Check(up >= kToday + kFar && up < kToday + kFar + kCircle && (up - kToday) % kCircle == 0, "the host goes over the latest friend, the sky stays");
  Check(WithFriends(kToday, kToday + kHour, kCircle) == kToday && WithFriends(kToday, kLatest + 1, kCircle) == kToday, "the host stays when a friend is a little ahead or wild");
  Check(WithHost(kToday + kFar, up) == up && WithFriends(up, up, kCircle) == up, "and then they agree");
}

}  // namespace

int main() {
  signal(SIGPIPE, SIG_IGN);
  LongWait wait;
  TestSeal();
  TestOnlineTime();
  TestCode();
  TestRandom();
  TestPost();
  TestChannel();
  TestGamePacket();
  TestMeeting();
  TestTwoTries();
  TestStrangePlaces();
  TestNobodyAnswers();
  TestTwoHomes();
  TestFour();
  TestThroughHost();
  TestNewHost();
  TestOldHostComesBack();
  TestHostGoesForGood();
  TestTwoTakeAtOnce();
  TestTwoRoomsMeet();
  TestGuestAway();
  TestTraffic();
  TestLostFriend();
  TestRouterPort();
  TestRouterWhenNeeded();
  wait.Finish();
  std::printf(g_failed ? "%d FAILED\n" : "all good\n", g_failed);
  return g_failed != 0;
}
