#include "meeting.h"

#include "mqtt.h"
#include "net.h"

#include <rex/logging.h>

#include <algorithm>
#include <cstring>

namespace gtav::online {

using net::Ip;
using room_wire::Post;
using std::chrono::milliseconds;
using std::chrono::seconds;

namespace {

constexpr uint8_t kKnock = 0, kPacket = 1, kAskDelay = 2, kTellDelay = 3;
constexpr size_t kStampBytes = 8;
constexpr milliseconds kAskDelayEvery = seconds(2);
constexpr uint32_t kStunCookie = 0x2112A442;
constexpr size_t kStunHeader = 20;
constexpr milliseconds kStunFirst = seconds(1), kStunKeep = seconds(25), kStunSecond = milliseconds(2500);
constexpr milliseconds kStunGiveUp = seconds(5);
constexpr milliseconds kConnectFor = seconds(8), kRetryBroker = seconds(10), kPing = seconds(30), kSilence = seconds(75);
constexpr milliseconds kPostEvery = seconds(2), kPostRarely = seconds(15), kPostOftenFor = seconds(60);
constexpr milliseconds kKnockEvery = milliseconds(200), kKnockFor = seconds(30), kStayAfterLink = seconds(3);
constexpr milliseconds kNoMeetingAfter = seconds(15), kNobodyAfter = seconds(60), kFarewell = milliseconds(1000);
constexpr milliseconds kFriendGone = seconds(15);
constexpr uint16_t kMqttKeepAlive = 60;
constexpr size_t kMostGuests = 16, kMostFromBroker = 4096;

uint32_t Big32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

uint16_t Big16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

std::pair<std::string, uint16_t> Split(const std::string& server) {
  const size_t colon = server.rfind(':');
  return {server.substr(0, colon), uint16_t(std::stoi(server.substr(colon + 1)))};
}

bool FromPublicNet(uint32_t ip) { return !net::IsPrivate(ip) && ip >> 24 != 0 && ip >> 28 < 14; }

}  // namespace

struct Meeting::Broker {
  enum class State { kDown, kConnecting, kGreeting, kUp };

  std::string name, client;
  Place place;
  net::Fd fd = net::kNoSocket;
  State state = State::kDown;
  seal::Bytes in, out;
  Clock::time_point retry{}, deadline{}, heard{}, next_ping{}, next_post{};
  uint64_t posted = 0;

  void Down(Clock::time_point now, const char* why) {
    REXSYS_INFO("[online] meeting place {}: {}", name, why);
    if (fd != net::kNoSocket) net::CloseFd(fd);
    fd = net::kNoSocket;
    state = State::kDown;
    in.clear(), out.clear();
    posted = 0;
    retry = now + kRetryBroker;
  }

  void Queue(const std::vector<uint8_t>& packet) { out.insert(out.end(), packet.begin(), packet.end()); }

  bool Flush() {
    while (!out.empty()) {
      const ssize_t sent = send(fd, out.data(), out.size(), 0);
      if (sent < 0) return net::InProgress();
      out.erase(out.begin(), out.begin() + sent);
    }
    return true;
  }
};

Meeting::Meeting(Side side, const std::string& code, std::vector<Place> home, const Servers& servers, Send send)
    : side_(side), servers_(servers), send_(std::move(send)), home_(std::move(home)), room_(room_wire::Enter(code)) {
  seal::Random(session_);
  for (const std::string& name : servers.stun) {
    const auto [host, port] = Split(name);
    if (const uint32_t ip = net::Resolve(host)) stun_.push_back({name, {ip, port}, {}, {}});
  }
  for (const std::string& name : servers.brokers) {
    const auto [host, port] = Split(name);
    const uint32_t ip = net::Resolve(host);
    if (!ip) continue;
    auto broker = std::make_unique<Broker>();
    broker->name = name;
    broker->place = {ip, port};
    std::array<uint8_t, 8> id;
    seal::Random(id);
    for (const uint8_t byte : id) broker->client += "0123456789abcdef"[byte & 15];
    brokers_.push_back(std::move(broker));
  }
}

Meeting::~Meeting() {
  std::lock_guard lock(mutex_);
  LeaveRoom();
}

void Meeting::Tick() {
  std::lock_guard lock(mutex_);
  const auto now = Clock::now();
  if (friend_ && friend_->best && now - friend_->heard > kFriendGone) LoseFriend(now);
  if (friend_ && friend_->best) AskDelay(now);
  if (!friend_ || !friend_->best) {
    TickStun(now);
    ChoosePlaces(now);
    Knock(now);
  } else if (!room_left_ && now - friend_->linked_at > kStayAfterLink) {
    LeaveRoom();
  }
  if (!room_left_)
    for (auto& broker : brokers_) TickBroker(*broker, now);
}

void Meeting::RouterOpened(uint16_t port) {
  std::lock_guard lock(mutex_);
  router_port_ = port;
}

void Meeting::TickStun(Clock::time_point now) {
  if (now < next_stun_) return;
  const bool known = std::all_of(stun_.begin(), stun_.end(), [](const Stun& s) { return s.seen.has_value(); });
  next_stun_ = now + (known || stun_rounds_ >= 5 ? kStunKeep : kStunFirst);
  ++stun_rounds_;
  for (Stun& server : stun_) {
    seal::Random(server.asked);
    std::array<uint8_t, kStunHeader> ask{0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42};
    std::copy(server.asked.begin(), server.asked.end(), ask.begin() + 8);
    send_(server.place, ask);
  }
}

bool Meeting::TakeStun(const Place& from, seal::View data) {
  const auto server = std::find_if(stun_.begin(), stun_.end(), [&](const Stun& s) { return s.place == from; });
  if (server == stun_.end()) return false;
  if (data.size() < kStunHeader || data[0] != 1 || data[1] != 1 || Big32(data.data() + 4) != kStunCookie ||
      !std::equal(server->asked.begin(), server->asked.end(), data.begin() + 8))
    return true;
  const size_t end = std::min(data.size(), kStunHeader + Big16(data.data() + 2));
  for (size_t at = kStunHeader; at + 4 <= end;) {
    const uint16_t type = Big16(data.data() + at), size = Big16(data.data() + at + 2);
    const uint8_t* value = data.data() + at + 4;
    if (at + 4 + size > end) break;
    if ((type == 0x0020 || type == 0x0001) && size >= 8 && value[1] == 1) {
      const bool mixed = type == 0x0020;
      server->seen = Place{Big32(value + 4) ^ (mixed ? kStunCookie : 0),
                           uint16_t(Big16(value + 2) ^ (mixed ? kStunCookie >> 16 : 0))};
      if (mixed) break;
    }
    at += 4 + ((size + 3u) & ~3u);
  }
  return true;
}

void Meeting::ChoosePlaces(Clock::time_point now) {
  std::vector<Place> places;
  const auto add = [&](const Place& place) {
    if (places.size() < room_wire::kMostPlaces && std::find(places.begin(), places.end(), place) == places.end())
      places.push_back(place);
  };
  size_t known = 0;
  for (const Stun& server : stun_)
    if (server.seen) add(*server.seen), ++known;
  const auto waited = now - started_;
  if (known < stun_.size() && waited < (known ? kStunSecond : kStunGiveUp)) return;
  if (const auto seen = std::ranges::find_if(stun_, [](const Stun& s) { return s.seen.has_value(); });
      router_port_ && seen != stun_.end())
    add({seen->seen->ip, router_port_});
  for (const Place& place : home_) add(place);
  if (places == places_) return;
  places_ = std::move(places);
  ++places_version_;
  REXSYS_INFO("[online] this console: {} of {} address servers answered, {} ways in", known, stun_.size(),
              places_.size());
}

void Meeting::TickBroker(Broker& broker, Clock::time_point now) {
  using State = Broker::State;
  switch (broker.state) {
    case State::kDown: {
      if (now < broker.retry) return;
      broker.fd = socket(AF_INET, SOCK_STREAM, 0);
      if (broker.fd == net::kNoSocket || !net::SetBlocking(broker.fd, false)) return broker.Down(now, "no socket");
#ifdef SO_NOSIGPIPE
      const int quiet = 1;
      setsockopt(broker.fd, SOL_SOCKET, SO_NOSIGPIPE, &quiet, sizeof(quiet));
#endif
      const sockaddr_in to = net::Address(broker.place.ip, broker.place.port);
      if (connect(broker.fd, reinterpret_cast<const sockaddr*>(&to), sizeof(to)) != 0 && !net::InProgress())
        return broker.Down(now, "cannot connect");
      broker.state = State::kConnecting;
      broker.deadline = now + kConnectFor;
      return;
    }
    case State::kConnecting: {
      if (now > broker.deadline) return broker.Down(now, "does not answer");
      if (!net::PollFd(broker.fd, POLLOUT, 0)) return;
      int error = 0;
      net::SockLen size = sizeof(error);
      getsockopt(broker.fd, SOL_SOCKET, SO_ERROR, &error, &size);
      if (error) return broker.Down(now, "refused");
      broker.Queue(mqtt::Connect(broker.client, kMqttKeepAlive));
      broker.state = State::kGreeting;
      break;
    }
    case State::kGreeting:
      if (now > broker.deadline) return broker.Down(now, "does not greet");
      break;
    case State::kUp:
      if (now - broker.heard > kSilence) return broker.Down(now, "went silent");
      if (now > broker.next_ping) {
        broker.Queue(mqtt::PingReq());
        broker.next_ping = now + kPing;
      }
      Post(broker, now);
      break;
  }
  if (!broker.Flush()) return broker.Down(now, "lost");
  Hear(broker, now);
}

void Meeting::Hear(Broker& broker, Clock::time_point now) {
  std::array<uint8_t, 1024> part;
  while (broker.in.size() < kMostFromBroker) {
    const ssize_t size = recv(broker.fd, part.data(), part.size(), 0);
    if (size == 0) return broker.Down(now, "closed");
    if (size < 0) {
      if (!net::InProgress()) return broker.Down(now, "lost");
      break;
    }
    broker.in.insert(broker.in.end(), part.begin(), part.begin() + size);
  }
  for (;;) {
    mqtt::Parsed packet;
    const long size = mqtt::Parse(broker.in.data(), broker.in.size(), packet, kMostFromBroker - 8);
    if (size < 0) return broker.Down(now, "speaks nonsense");
    if (size == 0) return;
    broker.heard = now;
    std::string_view topic;
    const uint8_t* payload = nullptr;
    size_t payload_size = 0;
    const Side other = side_ == Side::kHost ? Side::kGuest : Side::kHost;
    if (broker.state == Broker::State::kGreeting) {
      if (packet.type != mqtt::kConnack || packet.body_size < 2 || packet.body[1] != 0)
        return broker.Down(now, "does not let in");
      broker.state = Broker::State::kUp;
      broker.next_ping = now + kPing;
      broker.Queue(mqtt::Subscribe(1, room_wire::TopicOf(room_, other)));
      REXSYS_INFO("[online] meeting place {}: in the room", broker.name);
    } else if (mqtt::ReadPublish(packet, topic, payload, payload_size) && topic == room_wire::TopicOf(room_, other)) {
      if (const auto post = room_wire::OpenPost(room_, other, {payload, payload_size})) Met(*post, now);
    }
    broker.in.erase(broker.in.begin(), broker.in.begin() + size);
  }
}

void Meeting::Post(Broker& broker, Clock::time_point now) {
  const bool wanted = places_version_ && (side_ == Side::kGuest || friend_) && !(friend_ && friend_->best);
  if (!wanted || (broker.posted == places_version_ && now < broker.next_post)) return;
  const seal::Bytes post = room_wire::ClosePost(room_, {side_, session_, places_});
  broker.Queue(mqtt::Publish(room_wire::TopicOf(room_, side_), post.data(), post.size(), false));
  broker.posted = places_version_;
  broker.next_post = now + (now - started_ < kPostOftenFor ? kPostEvery : kPostRarely);
}

bool Meeting::Allowed(const Place& place, bool same_home) const {
  if (!place.port) return false;
  if (servers_.on_this_machine || FromPublicNet(place.ip)) return true;
  const bool home = place.ip >> 24 == 10 || place.ip >> 20 == 0xAC1 || place.ip >> 16 == 0xC0A8;
  return home && same_home;
}

void Meeting::Met(const room_wire::Post& post, Clock::time_point now) {
  const bool known = friend_ && friend_->session == post.session;
  if (friend_ && (friend_->best || (!known && now - friend_->met < kKnockFor))) return;
  if (!known) {
    if (!channels_.contains(post.session)) {
      if (channels_.size() >= kMostGuests) return;
      channels_.emplace(post.session, side_ == Side::kHost ? room_wire::Channel(room_, side_, session_, post.session)
                                                           : room_wire::Channel(room_, side_, post.session, session_));
    }
    friend_.emplace();
    friend_->session = post.session;
    friend_->met = now;
    friend_->channel = &channels_.at(post.session);
    for (auto& broker : brokers_) broker->next_post = now;
    no_route_ = false;
    REXSYS_INFO("[online] a friend is in the room");
  }
  const bool same_home = std::any_of(post.places.begin(), post.places.end(), [&](const Place& theirs) {
    return std::any_of(stun_.begin(), stun_.end(), [&](const Stun& s) { return s.seen && s.seen->ip == theirs.ip; });
  });
  friend_->places.clear();
  for (const Place& place : post.places)
    if (Allowed(place, same_home)) friend_->places.push_back(place);
}

void Meeting::Knock(Clock::time_point now) {
  if (!friend_ || now < friend_->next_knock || no_route_) return;
  if (now - friend_->met > kKnockFor) {
    no_route_ = true;
    REXSYS_WARN("[online] the friend is in the room, but nothing gets through to them directly");
    return;
  }
  friend_->next_knock = now + kKnockEvery;
  for (const Place& place : friend_->places) SealAndSend(place, kKnock, {});
}

void Meeting::SealAndSend(const Place& to, uint8_t kind, seal::View plain) {
  seal::Bytes whole = {kind};
  whole.insert(whole.end(), plain.begin(), plain.end());
  send_(to, friend_->channel->Close(whole));
}

std::optional<seal::Bytes> Meeting::Take(const Place& from, seal::View data) {
  std::lock_guard lock(mutex_);
  const auto now = Clock::now();
  if (!allowance_.Spend(now) || TakeStun(from, data) || !friend_) return std::nullopt;
  auto plain = friend_->channel->Open(data);
  if (!plain || plain->empty()) return std::nullopt;
  friend_->heard = now;
  if (!friend_->best) {
    friend_->linked_at = now;
    no_route_ = false;
    REXSYS_INFO("[online] the friend is on the line directly");
    SealAndSend(from, kKnock, {});
  }
  friend_->best = from;
  const uint8_t kind = plain->front();
  plain->erase(plain->begin());
  if (kind == kPacket) return plain;
  if (kind == kAskDelay && plain->size() == kStampBytes) SealAndSend(from, kTellDelay, *plain);
  if (kind == kTellDelay && plain->size() == kStampBytes) HearDelay(*plain, now);
  return std::nullopt;
}

void Meeting::AskDelay(Clock::time_point now) {
  if (now < friend_->next_ask) return;
  friend_->next_ask = now + kAskDelayEvery;
  std::array<uint8_t, kStampBytes> stamp;
  const uint64_t at = uint64_t((now - started_).count());
  for (size_t i = 0; i < kStampBytes; ++i) stamp[i] = uint8_t(at >> (8 * i));
  SealAndSend(*friend_->best, kAskDelay, stamp);
}

void Meeting::HearDelay(seal::View stamp, Clock::time_point now) {
  uint64_t at = 0;
  for (size_t i = 0; i < kStampBytes; ++i) at |= uint64_t(stamp[i]) << (8 * i);
  const std::chrono::duration<double, std::milli> took = now - started_ - Clock::duration(at);
  if (took.count() < 0 || took > kFriendGone) return;
  friend_->delay = friend_->delay ? (*friend_->delay * 7 + took) / 8 : took;
}

Meeting::Traffic Meeting::TakeTraffic() {
  std::lock_guard lock(mutex_);
  if (!friend_ || !friend_->best) return {};
  Counted& last = counted_[friend_->session];
  const Counted now{friend_->channel->Newest(), friend_->channel->Came()};
  const uint64_t sent = now.newest - last.newest, came = now.came - last.came;
  last = now;
  Traffic traffic{came, sent > came ? sent - came : 0, std::nullopt};
  if (friend_->delay) traffic.delay = std::chrono::duration_cast<milliseconds>(*friend_->delay);
  return traffic;
}

void Meeting::Say(seal::View plain) {
  std::lock_guard lock(mutex_);
  if (friend_ && friend_->best) SealAndSend(*friend_->best, kPacket, plain);
}

void Meeting::LeaveRoom() {
  if (room_left_) return;
  room_left_ = true;
  const auto now = Clock::now();
  for (auto& broker : brokers_) {
    if (broker->state == Broker::State::kUp) broker->Queue(mqtt::Disconnect());
  }
  for (auto& broker : brokers_) {
    while (broker->state == Broker::State::kUp && !broker->out.empty() && Clock::now() - now < kFarewell) {
      if (!broker->Flush()) break;
      if (!broker->out.empty()) net::PollFd(broker->fd, POLLOUT, 20);
    }
    if (broker->fd == net::kNoSocket) continue;
    net::CloseFd(broker->fd);
    broker->fd = net::kNoSocket;
    broker->state = Broker::State::kDown;
  }
  REXSYS_INFO("[online] the room is left");
}

void Meeting::LoseFriend(Clock::time_point now) {
  REXSYS_INFO("[online] nothing from the friend any more: back to the room, with the same code");
  friend_.reset();
  started_ = now;
  room_left_ = false;
  places_.clear();
  places_version_ = 0;
  next_stun_ = now;
  stun_rounds_ = 0;
  for (Stun& server : stun_) server.seen.reset();
  for (auto& broker : brokers_) {
    if (broker->state != Broker::State::kDown) continue;
    broker->in.clear(), broker->out.clear();
    broker->posted = 0;
    broker->retry = now;
  }
}

bool Meeting::RoomOpen() const {
  std::lock_guard lock(mutex_);
  return places_version_ && std::any_of(brokers_.begin(), brokers_.end(),
                                        [](const auto& broker) { return broker->state == Broker::State::kUp; });
}

bool Meeting::FriendHere() const {
  std::lock_guard lock(mutex_);
  return friend_.has_value();
}

bool Meeting::Linked() const {
  std::lock_guard lock(mutex_);
  return friend_ && friend_->best;
}

bool Meeting::RoomLeft() const {
  std::lock_guard lock(mutex_);
  return room_left_;
}

Trouble Meeting::Why() const {
  std::lock_guard lock(mutex_);
  if (friend_ && friend_->best) return Trouble::kNone;
  if (no_route_) return Trouble::kNoRoute;
  const auto waited = Clock::now() - started_;
  const bool met = std::any_of(brokers_.begin(), brokers_.end(),
                               [](const auto& broker) { return broker->state == Broker::State::kUp; });
  const bool seen = std::any_of(stun_.begin(), stun_.end(), [](const Stun& s) { return s.seen.has_value(); });
  if (!met && waited > kNoMeetingAfter) return seen ? Trouble::kNoMeeting : Trouble::kNoNetwork;
  if (side_ == Side::kGuest && !friend_ && waited > kNobodyAfter) return Trouble::kNobody;
  return Trouble::kNone;
}

}  // namespace gtav::online
