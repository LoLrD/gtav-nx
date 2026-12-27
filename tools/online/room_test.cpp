#include "game_packet.h"
#include "meeting.h"
#include "mqtt.h"
#include "net.h"
#include "room_code.h"
#include "room_wire.h"
#include "seal.h"

#include <signal.h>
#include <sys/wait.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <list>
#include <map>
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
  size_t Kept() {
    std::lock_guard lock(mutex_);
    return kept_.size();
  }
  std::string Seen() {
    std::lock_guard lock(mutex_);
    return seen_;
  }
  int Guests() {
    std::lock_guard lock(mutex_);
    return int(clients_.size());
  }

 private:
  struct Client {
    net::Fd fd;
    seal::Bytes in;
    std::string wants, will;
    bool polite = false;
  };

  void Give(const std::string& topic, const seal::Bytes& data, bool keep) {
    if (keep && data.empty()) kept_.erase(topic);
    if (keep && !data.empty()) kept_[topic] = data;
    const auto packet = mqtt::Publish(topic, data.data(), data.size(), false);
    for (Client& client : clients_)
      if (client.wants == topic) send(client.fd, packet.data(), packet.size(), 0);
  }

  void Handle(Client& client, const mqtt::Parsed& packet) {
    const auto text = [&](size_t& at) {
      const size_t size = size_t(packet.body[at]) << 8 | packet.body[at + 1];
      std::string out(reinterpret_cast<const char*>(packet.body + at + 2), size);
      at += 2 + size;
      return out;
    };
    if (packet.type == mqtt::kConnect) {
      size_t at = 10;
      text(at);
      if (packet.body[7] & 4) client.will = text(at);
      const uint8_t welcome[] = {mqtt::kConnack << 4, 2, 0, 0};
      send(client.fd, welcome, sizeof(welcome), 0);
    } else if (packet.type == mqtt::kSubscribe) {
      size_t at = 2;
      client.wants = text(at);
      const uint8_t done[] = {mqtt::kSuback << 4, 3, packet.body[0], packet.body[1], 0};
      send(client.fd, done, sizeof(done), 0);
      if (const auto it = kept_.find(client.wants); it != kept_.end()) {
        const auto old = mqtt::Publish(it->first, it->second.data(), it->second.size(), true);
        send(client.fd, old.data(), old.size(), 0);
      }
    } else if (packet.type == mqtt::kPublish) {
      std::string_view topic;
      const uint8_t* data = nullptr;
      size_t size = 0;
      if (mqtt::ReadPublish(packet, topic, data, size)) Give(std::string(topic), {data, data + size}, packet.flags & 1);
    } else if (packet.type == mqtt::kDisconnect) {
      client.polite = true;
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
      if (polls[0].revents) clients_.push_back({accept(fd_, nullptr, nullptr), {}, {}, {}});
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
        const std::string will = it->polite ? std::string() : it->will;
        close(it->fd);
        it = clients_.erase(it);
        if (!will.empty()) Give(will, {}, true);
      }
    }
  }

  uint16_t port_ = 0;
  net::Fd fd_;
  std::mutex mutex_;
  std::list<Client> clients_;
  std::map<std::string, seal::Bytes> kept_;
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
        if (packet) (*packet == seal::Bytes{'g', 't', 'a'} ? heard_ : wrong_)++;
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
bool Within(std::chrono::milliseconds time, const Fn& fn) {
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
  Check(Within(5s, [&] { return broker1.Kept() == 1 && broker2.Kept() == 1; }), "the host's room is open on both meeting places");
  std::this_thread::sleep_for(500ms);
  Console wrong(Side::kGuest, room_code::Make(), servers);
  Console guest(Side::kGuest, code, servers);
  Check(Within(5s, [&] { return host->Linked() && guest->Linked(); }), "the friend with the code is linked directly");
  Check(!wrong->Linked(), "a guest with another code is not");
  for (int i = 0; i < 200; ++i) host->Say(seal::Of("gta")), guest->Say(seal::Of("gta"));
  Check(Within(2s, [&] { return host.Heard() == 200 && guest.Heard() == 200; }), "200 packets each way, all arrive");
  Check(Within(6s, [&] { return host->RoomLeft() && guest->RoomLeft() && !broker1.Kept() && !broker2.Kept(); }),
        "after the link both leave and the room is gone");
  Check(broker1.Seen().find(code) == std::string::npos && broker1.Seen().find("127.0.0.1") == std::string::npos &&
            broker1.Seen().find(std::string("\x7f\0\0\1", 4)) == std::string::npos,
        "the meeting place saw neither the code nor an address");
  std::mt19937 random(3);
  const int before = host.Heard();
  for (int i = 0; i < 3000; ++i) wrong.Throw(host.Here(), Noise(random, random() % 1400));
  std::this_thread::sleep_for(1500ms);
  for (int i = 0; i < 50; ++i) guest->Say(seal::Of("gta")), host->Say(seal::Of("gta"));
  Check(Within(2s, [&] { return host.Heard() == before + 50 && guest.Heard() == 250; }) && !host.Wrong() && !guest.Wrong(),
        "a stranger's 3000 packets change nothing: the friends still talk");
}

void TestVanished() {
  FakeStun stun;
  FakeBroker broker;
  const Meeting::Servers servers{{stun.Name()}, {broker.Name()}, true};
  const pid_t child = fork();
  if (!child) {
    Console host(Side::kHost, "ABCDEFGHJK", servers);
    std::this_thread::sleep_for(60s);
    _exit(0);
  }
  const bool open = Within(8s, [&] { return broker.Kept() == 1; });
  kill(child, SIGKILL);
  waitpid(child, nullptr, 0);
  Check(open && Within(3s, [&] { return broker.Kept() == 0; }), "a host that vanished leaves no room behind");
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

}  // namespace

int main() {
  signal(SIGPIPE, SIG_IGN);
  TestVanished();
  TestSeal();
  TestCode();
  TestPost();
  TestChannel();
  TestGamePacket();
  TestMeeting();
  TestStrangePlaces();
  TestNobodyAnswers();
  std::printf(g_failed ? "%d FAILED\n" : "all good\n", g_failed);
  return g_failed != 0;
}
