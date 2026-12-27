#include "meeting.h"
#include "net.h"
#include "room_code.h"

#include <ifaddrs.h>
#include <net/if.h>
#include <signal.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

using namespace gtav::online;
using namespace std::chrono_literals;
using room_wire::Place;
using room_wire::Side;
using Clock = std::chrono::steady_clock;

namespace {

uint32_t HomeAddress() {
  uint32_t ip = 0;
  ifaddrs* all = nullptr;
  if (getifaddrs(&all) != 0) return 0;
  for (const ifaddrs* i = all; i && !ip; i = i->ifa_next)
    if (i->ifa_addr && i->ifa_addr->sa_family == AF_INET && (i->ifa_flags & IFF_UP) && !(i->ifa_flags & IFF_LOOPBACK))
      ip = ntohl(reinterpret_cast<const sockaddr_in*>(i->ifa_addr)->sin_addr.s_addr);
  freeifaddrs(all);
  return ip;
}

class Console {
 public:
  Console(Side side, const std::string& code, uint16_t port, const Meeting::Servers& servers) {
    fd_ = socket(AF_INET, SOCK_DGRAM, 0);
    const sockaddr_in here = net::Address(INADDR_ANY, port);
    if (bind(fd_, reinterpret_cast<const sockaddr*>(&here), sizeof(here)) != 0) std::exit(2);
    meeting_ = std::make_unique<Meeting>(side, code, std::vector<Place>{{HomeAddress(), port}}, servers,
                                         [this](const Place& to, seal::View data) {
                                           const sockaddr_in address = net::Address(to.ip, to.port);
                                           sendto(fd_, data.data(), data.size(), 0,
                                                  reinterpret_cast<const sockaddr*>(&address), sizeof(address));
                                         });
    thread_ = std::thread([this] { Run(); });
  }
  ~Console() {
    stop_ = true;
    thread_.join();
    meeting_.reset();
    close(fd_);
  }
  Meeting* operator->() { return meeting_.get(); }
  int Heard() const { return heard_; }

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
        heard_ += meeting_->Take({ntohl(from.sin_addr.s_addr), ntohs(from.sin_port)}, {in, size_t(got)}).has_value();
      }
    }
  }

  net::Fd fd_ = net::kNoSocket;
  std::unique_ptr<Meeting> meeting_;
  std::atomic<bool> stop_{false};
  std::atomic<int> heard_{0};
  std::thread thread_;
};

template <class Fn>
bool Report(const char* what, Clock::duration time, const Fn& fn) {
  const auto start = Clock::now();
  bool done = false;
  while (!(done = fn()) && Clock::now() - start < time) std::this_thread::sleep_for(5ms);
  std::printf("%-46s %s, %.1f s\n", what, done ? "yes" : "NO", std::chrono::duration<double>(Clock::now() - start).count());
  std::fflush(stdout);
  return done;
}

}  // namespace

int main(int count, char** words) {
  signal(SIGPIPE, SIG_IGN);
  Meeting::Servers servers;
  bool rooms = false;
  for (int i = 1; i < count; ++i) {
    if (std::string(words[i]) == "--") rooms = true;
    else (rooms ? servers.brokers : servers.stun).push_back(words[i]);
  }
  const std::string code = room_code::Make();
  Console host(Side::kHost, code, 31000, servers);
  bool good = Report("the room is open", 20s, [&] { return host->RoomOpen(); });
  Console guest(Side::kGuest, code, 31010, servers);
  good &= Report("the two are linked directly", 40s, [&] { return host->Linked() && guest->Linked(); });
  for (int i = 0; i < 100; ++i) host->Say(seal::Of("gta")), guest->Say(seal::Of("gta"));
  good &= Report("100 packets each way", 3s, [&] { return host.Heard() == 100 && guest.Heard() == 100; });
  good &= Report("both have left the room", 10s, [&] { return host->RoomLeft() && guest->RoomLeft(); });
  Console late(Side::kGuest, code, 31020, servers);
  std::this_thread::sleep_for(8s);
  const bool gone = !late->FriendHere() && late->Why() == Trouble::kNone;
  std::printf("%-46s %s\n", "a late guest finds the room empty", gone ? "yes" : "NO");
  return !(good && gone);
}
