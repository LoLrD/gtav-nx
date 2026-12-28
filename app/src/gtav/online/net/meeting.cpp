#include "meeting.h"

#include "mqtt.h"
#include "net.h"

#include <rex/logging.h>

#include <algorithm>
#include <cstring>
#include <tuple>

namespace gtav::online {

using net::Ip;
using room_wire::Post;
using std::chrono::milliseconds;
using std::chrono::seconds;

namespace {

constexpr uint8_t kKnock = 0, kPacket = 1, kAskDelay = 2, kTellDelay = 3, kMembers = 4, kPassOn = 5, kPassedOn = 6;
constexpr uint8_t kGeneration = 3;
constexpr size_t kMemberBytes = std::tuple_size_v<room_wire::SessionId>, kPlaceBytes = 6;
constexpr milliseconds kThroughHostAfter = seconds(10), kKnockSeldom = seconds(5), kListEvery = seconds(3), kTakeRoomAfter = seconds(20);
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
constexpr milliseconds kFriendGone = seconds(15), kAskRouterAfter = seconds(8);
constexpr uint16_t kMqttKeepAlive = 60;
constexpr size_t kMostGuests = 16, kMostFromBroker = 4096;

uint32_t Big32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

uint16_t Big16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }

std::pair<std::string, uint16_t> Split(const std::string& server) {
  const size_t colon = server.rfind(':');
  return {server.substr(0, colon), uint16_t(std::stoi(server.substr(colon + 1)))};
}

bool IsNew(const Meeting::Member& member) { return member[0] == kGeneration; }

seal::Bytes With(uint8_t kind, seal::View plain) {
  seal::Bytes whole = {kind};
  whole.insert(whole.end(), plain.begin(), plain.end());
  return whole;
}

void PutPlace(seal::Bytes& out, const Meeting::Place& place) {
  for (int shift = 24; shift >= 0; shift -= 8) out.push_back(uint8_t(place.ip >> shift));
  out.push_back(uint8_t(place.port >> 8));
  out.push_back(uint8_t(place.port));
}

bool FromPublicNet(uint32_t ip) { return !net::IsPrivate(ip) && ip >> 24 != 0 && ip >> 28 < 14; }

bool PortPerFriend(const std::vector<Meeting::Place>& places) {
  const auto home = std::ranges::find_if(places, [](const Meeting::Place& place) { return !FromPublicNet(place.ip); });
  return home - places.begin() > 1;
}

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
  seal::Random(me_);
  me_[0] = kGeneration;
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
  TickRoom(now);
  const bool unreached = std::ranges::any_of(friends_, [](const auto& it) { return !it.second.best; });
  if (!room_left_ || unreached) {
    TickStun(now);
    ChoosePlaces(now);
  }
  TickFriends(now);
  if (!room_left_)
    for (auto& broker : brokers_) TickBroker(*broker, now);
}

void Meeting::TickRoom(Clock::time_point now) {
  const size_t gone = std::erase_if(friends_, [&](const auto& it) {
    return it.second.Reached() ? now - it.second.heard > kFriendGone : now - it.second.met > kKnockFor * 2;
  });
  if (gone) {
    REXSYS_INFO("[online] nothing from {} of the friends any more, {} left", gone, friends_.size());
    for (Stun& server : stun_) server.seen.reset();
    next_stun_ = now;
    stun_rounds_ = 0;
    if (friends_.empty()) started_ = now;
    if (side_ == Side::kGuest && !HostReached()) started_ = host_lost_ = now;
  }
  if (side_ == Side::kGuest && host_lost_ != Clock::time_point{} && !HostReached() && now - host_lost_ > kTakeRoomAfter &&
      std::ranges::none_of(friends_, [&](const auto& it) { return it.second.Reached() && it.first < me_; }))
    KeepRoom(now);
  const bool wants = WantsRoom(now);
  if (wants && room_left_) EnterRoom(now);
  else if (!wants && !room_left_) LeaveRoom();
}

bool Meeting::HostReached() const {
  if (!host_) return false;
  const auto it = friends_.find(*host_);
  return it != friends_.end() && it->second.best;
}

bool Meeting::OthersReached(const Member& but) const {
  return std::ranges::any_of(friends_, [&](const auto& it) { return it.first != but && it.second.Reached(); });
}

bool Meeting::WantsRoom(Clock::time_point now) const {
  if (side_ == Side::kGuest) return !HostReached() || now - friends_.at(*host_).linked_at <= kStayAfterLink;
  return std::ranges::count_if(friends_, [&](const auto& it) {
           return it.second.Reached() && now - it.second.linked_at > kStayAfterLink;
         }) + 1 < ptrdiff_t(kMostTogether);
}

void Meeting::TickFriends(Clock::time_point now) {
  for (auto& [member, it] : friends_) {
    if (!it.best) Knock(member, it, now);
    if (it.Reached() && now >= it.next_ask) {
      it.next_ask = now + kAskDelayEvery;
      std::array<uint8_t, kStampBytes> stamp;
      const uint64_t at = uint64_t((now - born_).count());
      for (size_t i = 0; i < kStampBytes; ++i) stamp[i] = uint8_t(at >> (8 * i));
      SealAndSend(member, it, kAskDelay, stamp);
    }
  }
  if (side_ == Side::kHost) TellMembers(now);
}

void Meeting::TakeTheRoom() {
  std::lock_guard lock(mutex_);
  if (side_ == Side::kGuest) KeepRoom(Clock::now());
}

void Meeting::KeepRoom(Clock::time_point now) {
  side_ = Side::kHost;
  ++term_;
  host_.reset();
  host_lost_ = {};
  started_ = now;
  for (auto& it : friends_) it.second.next_list = {};
  REXSYS_INFO("[online] this console keeps the room now");
}

bool Meeting::NeedsRouter() const {
  std::lock_guard lock(mutex_);
  const auto now = Clock::now();
  return std::ranges::any_of(friends_, [&](const auto& it) {
    return !it.second.best && now - it.second.met > kAskRouterAfter && (side_ == Side::kHost || host_ == it.first);
  });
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
  const bool opened = router_port_ && known;
  if (opened && places.size() > 1) places.resize(1), add({places.front().ip, router_port_});
  for (const Place& place : home_) add(place);
  if (opened) add({places.front().ip, router_port_});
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
    if (broker.state == Broker::State::kGreeting) {
      if (packet.type != mqtt::kConnack || packet.body_size < 2 || packet.body[1] != 0)
        return broker.Down(now, "does not let in");
      broker.state = Broker::State::kUp;
      broker.next_ping = now + kPing;
      broker.Queue(mqtt::Subscribe(1, room_wire::TopicOf(room_, Side::kHost)));
      broker.Queue(mqtt::Subscribe(2, room_wire::TopicOf(room_, Side::kGuest)));
      REXSYS_INFO("[online] meeting place {}: in the room", broker.name);
    } else if (mqtt::ReadPublish(packet, topic, payload, payload_size)) {
      for (const Side side : {Side::kHost, Side::kGuest}) {
        if (topic != room_wire::TopicOf(room_, side)) continue;
        const auto post = room_wire::OpenPost(room_, side, {payload, payload_size});
        if (!post || post->session == me_) continue;
        if (side == Side::kHost) HearHost(*post, now);
        else if (side_ == Side::kHost) Met(*post, now);
      }
    }
    broker.in.erase(broker.in.begin(), broker.in.begin() + size);
  }
}

void Meeting::Post(Broker& broker, Clock::time_point now) {
  const bool asks = side_ == Side::kGuest ? !HostReached() : had_friends_ && friends_.empty();
  const bool answers = side_ == Side::kHost && std::ranges::any_of(friends_, [](const auto& it) { return !it.second.best && !it.second.no_route; });
  if (!places_version_ || (!asks && !answers) || (broker.posted == places_version_ && now < broker.next_post)) return;
  if (asks) Publish(broker, Side::kGuest);
  if (answers) Publish(broker, Side::kHost);
  broker.posted = places_version_;
  broker.next_post = now + (now - started_ < kPostOftenFor || answers ? kPostEvery : kPostRarely);
}

void Meeting::Publish(Broker& broker, Side side) {
  std::vector<Place> places = places_;
  if (side == Side::kHost) places.insert(places.begin(), Place{0, term_});
  places.resize(std::min(places.size(), room_wire::kMostPlaces));
  const seal::Bytes post = room_wire::ClosePost(room_, {side, me_, places});
  broker.Queue(mqtt::Publish(room_wire::TopicOf(room_, side), post.data(), post.size(), false));
}

bool Meeting::Allowed(const Place& place, bool same_home) const {
  if (!place.port) return false;
  if (servers_.on_this_machine || FromPublicNet(place.ip)) return true;
  const bool home = place.ip >> 24 == 10 || place.ip >> 20 == 0xAC1 || place.ip >> 16 == 0xC0A8;
  return home && same_home;
}

Meeting::Friend* Meeting::Know(const Member& member, const std::vector<Place>& places, bool by_role, Clock::time_point now) {
  auto at = friends_.find(member);
  if (at == friends_.end()) {
    if (friends_.size() + 1 >= kMostTogether) return nullptr;
    if (!channels_.contains(member)) {
      if (channels_.size() >= kMostGuests) return nullptr;
      const bool first = by_role ? side_ == Side::kHost : me_ < member;
      channels_.emplace(member, room_wire::Channel(room_, first ? Side::kHost : Side::kGuest, first ? me_ : member, first ? member : me_));
    }
    at = friends_.emplace(member, Friend{}).first;
    at->second.channel = &channels_.at(member);
    at->second.met = now;
    for (auto& broker : brokers_) broker->next_post = now;
    REXSYS_INFO("[online] a friend is in the room");
  } else if (at->second.no_route && now - at->second.met > kKnockFor + seconds(15)) {
    at->second.no_route = false;
    at->second.met = now;
  }
  const bool same_home = std::ranges::any_of(places, [&](const Place& theirs) {
    return std::ranges::any_of(stun_, [&](const Stun& s) { return s.seen && s.seen->ip == theirs.ip; });
  });
  at->second.all_places = places;
  at->second.places.clear();
  std::ranges::copy_if(places, std::back_inserter(at->second.places), [&](const Place& place) { return Allowed(place, same_home); });
  return &at->second;
}

void Meeting::Met(const room_wire::Post& post, Clock::time_point now) { Know(post.session, post.places, !IsNew(post.session), now); }

void Meeting::HearHost(const room_wire::Post& post, Clock::time_point now) {
  std::vector<Place> places = post.places;
  uint8_t term = 0;
  if (!places.empty() && !places.front().ip) {
    term = uint8_t(places.front().port);
    places.erase(places.begin());
  }
  if (side_ == Side::kHost) {
    Know(post.session, places, !IsNew(post.session), now);
    return;
  }
  if (host_ && *host_ != post.session && (term < term_ || (term == term_ && HostReached()))) {
    return;
  }
  if (!Know(post.session, places, !IsNew(post.session), now)) return;
  host_ = post.session;
  term_ = term;
}

void Meeting::Knock(const Member& member, Friend& it, Clock::time_point now) {
  if (now < it.next_knock || it.no_route) return;
  const bool guests = side_ == Side::kGuest && host_ != member && HostReached();
  if (now - it.met > kKnockFor && !guests) {
    it.no_route = true;
    REXSYS_WARN("[online] the friend is in the room, but nothing gets through to them directly");
    return;
  }
  it.next_knock = now + (now - it.met > kKnockFor ? kKnockSeldom : kKnockEvery);
  for (const Place& place : it.places) send_(place, it.channel->Close(With(kKnock, {})));
  if (guests && !it.through_host && now - it.met > kThroughHostAfter) {
    it.through_host = true;
    SealAndSend(member, it, kKnock, {});
    it.through_host = false;
  }
}

void Meeting::SealAndSend(const Member& to, Friend& it, uint8_t kind, seal::View plain) {
  const seal::Bytes letter = it.channel->Close(With(kind, plain));
  if (it.best) return send_(*it.best, letter);
  if (!it.through_host || !HostReached()) return;
  seal::Bytes wrapped(to.begin(), to.end());
  wrapped.insert(wrapped.end(), letter.begin(), letter.end());
  Friend& host = friends_.at(*host_);
  send_(*host.best, host.channel->Close(With(kPassOn, wrapped)));
}

void Meeting::PassOn(const Member& from, seal::View letter) {
  if (side_ != Side::kHost || letter.size() <= kMemberBytes || !passing_.Spend(Clock::now())) return;
  Member to;
  std::copy_n(letter.begin(), kMemberBytes, to.begin());
  const auto at = friends_.find(to);
  if (at == friends_.end() || !at->second.best || to == from) return;
  seal::Bytes wrapped(from.begin(), from.end());
  wrapped.insert(wrapped.end(), letter.begin() + kMemberBytes, letter.end());
  SealAndSend(to, at->second, kPassedOn, wrapped);
}

void Meeting::TellMembers(Clock::time_point now) {
  for (auto& [member, it] : friends_) {
    if (!it.best || !IsNew(member) || now < it.next_list) continue;
    it.next_list = now + kListEvery;
    seal::Bytes list = {term_, 0};
    for (const auto& [other, known] : friends_) {
      if (other == member || !known.best || !IsNew(other)) continue;
      ++list[1];
      list.insert(list.end(), other.begin(), other.end());
      std::vector<Place> places = {*known.best};
      std::ranges::copy_if(known.all_places, std::back_inserter(places), [&](const Place& place) { return place != *known.best; });
      places.resize(std::min(places.size(), room_wire::kMostPlaces));
      list.push_back(uint8_t(places.size()));
      for (const Place& place : places) PutPlace(list, place);
    }
    SealAndSend(member, it, kMembers, list);
  }
}

void Meeting::HearMembers(const Member& from, seal::View list, Clock::time_point now) {
  if (list.size() < 2) return;
  const uint8_t term = list[0], count = list[1];
  if (side_ == Side::kHost) {
    const auto mine = std::tuple(OthersReached(from), term_, from), theirs = std::tuple(count > 0, term, me_);
    if (theirs < mine) return;
    REXSYS_INFO("[online] somebody else keeps this room: this console is a guest now");
    side_ = Side::kGuest;
  } else if (host_ != from && HostReached()) {
    return;
  }
  host_ = from;
  term_ = term;
  size_t at = 2;
  for (uint8_t i = 0; i < count; ++i) {
    if (at + kMemberBytes + 1 > list.size()) return;
    Member member;
    std::copy_n(list.begin() + ptrdiff_t(at), kMemberBytes, member.begin());
    const size_t places_count = list[at + kMemberBytes];
    at += kMemberBytes + 1;
    if (places_count > room_wire::kMostPlaces || at + places_count * kPlaceBytes > list.size()) return;
    std::vector<Place> places;
    for (size_t k = 0; k < places_count; ++k, at += kPlaceBytes)
      places.push_back({Big32(list.data() + at), Big16(list.data() + at + 4)});
    if (member != me_ && IsNew(member)) Know(member, places, false, now);
  }
}

void Meeting::Reach(Friend& it, Clock::time_point now) {
  if (!it.Reached()) it.linked_at = now;
  had_friends_ = true;
  it.heard = now;
  it.no_route = false;
}

std::optional<Meeting::Word> Meeting::Take(const Place& from, seal::View data) {
  std::lock_guard lock(mutex_);
  const auto now = Clock::now();
  if (!allowance_.Spend(now) || TakeStun(from, data)) return std::nullopt;
  for (const bool known_place : {true, false}) {
    for (auto& [member, it] : friends_) {
      if ((it.best == from) != known_place) continue;
      const auto plain = it.channel->Open(data);
      if (!plain || plain->empty()) continue;
      Reach(it, now);
      if (!it.best) {
        REXSYS_INFO("[online] the friend is on the line directly");
        for (auto& other : friends_) other.second.next_list = {};
        it.best = from;
        SealAndSend(member, it, kKnock, {});
      }
      it.best = from;
      it.through_host = false;
      return Read(member, *plain, false, now);
    }
  }
  return std::nullopt;
}

std::optional<Meeting::Word> Meeting::Read(const Member& from, seal::View plain, bool passed_on, Clock::time_point now) {
  Friend& it = friends_.at(from);
  const uint8_t kind = plain.front();
  const seal::View rest = plain.subspan(1);
  if (kind == kPacket) return Word{from, {rest.begin(), rest.end()}};
  if (kind == kAskDelay && rest.size() == kStampBytes) SealAndSend(from, it, kTellDelay, rest);
  if (kind == kTellDelay && rest.size() == kStampBytes) HearDelay(it, rest, now);
  if (passed_on) return std::nullopt;
  if (kind == kMembers) HearMembers(from, rest, now);
  if (kind == kPassOn) PassOn(from, rest);
  if (kind != kPassedOn || host_ != from || rest.size() <= kMemberBytes) return std::nullopt;
  Member writer;
  std::copy_n(rest.begin(), kMemberBytes, writer.begin());
  const auto at = friends_.find(writer);
  if (at == friends_.end() || writer == from) return std::nullopt;
  const auto letter = at->second.channel->Open(rest.subspan(kMemberBytes));
  if (!letter || letter->empty()) return std::nullopt;
  const bool first = !at->second.Reached();
  Reach(at->second, now);
  if (first) {
    REXSYS_INFO("[online] a friend is on the line through the host");
    at->second.through_host = true;
    SealAndSend(writer, at->second, kKnock, {});
  }
  return Read(writer, *letter, true, now);
}

void Meeting::HearDelay(Friend& it, seal::View stamp, Clock::time_point now) {
  uint64_t at = 0;
  for (size_t i = 0; i < kStampBytes; ++i) at |= uint64_t(stamp[i]) << (8 * i);
  const std::chrono::duration<double, std::milli> took = now - born_ - Clock::duration(at);
  if (took.count() < 0 || took > kFriendGone) return;
  it.delay = it.delay ? (*it.delay * 7 + took) / 8 : took;
}

Meeting::Traffic Meeting::TakeTraffic() {
  std::lock_guard lock(mutex_);
  Traffic traffic;
  for (const auto& [member, it] : friends_) {
    if (!it.Reached()) continue;
    Counted& last = counted_[member];
    const Counted now{it.channel->Newest(), it.channel->Came()};
    const uint64_t sent = now.newest - last.newest, came = now.came - last.came;
    last = now;
    traffic.came += came;
    traffic.lost += sent > came ? sent - came : 0;
    if (it.delay) traffic.delay = std::max(traffic.delay.value_or(milliseconds(0)), std::chrono::duration_cast<milliseconds>(*it.delay));
  }
  return traffic;
}

void Meeting::Say(const Member& to, seal::View plain) {
  std::lock_guard lock(mutex_);
  if (const auto at = friends_.find(to); at != friends_.end() && at->second.Reached()) SealAndSend(to, at->second, kPacket, plain);
}

void Meeting::SayToAll(seal::View plain) {
  std::lock_guard lock(mutex_);
  for (auto& [member, it] : friends_)
    if (it.Reached()) SealAndSend(member, it, kPacket, plain);
}

void Meeting::EnterRoom(Clock::time_point now) {
  REXSYS_INFO("[online] back to the room, with the same code");
  started_ = now;
  room_left_ = false;
  places_.clear();
  places_version_ = 0;
  next_stun_ = now;
  stun_rounds_ = 0;
  for (auto& broker : brokers_) {
    if (broker->state != Broker::State::kDown) continue;
    broker->in.clear(), broker->out.clear();
    broker->posted = 0;
    broker->retry = now;
  }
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

std::vector<Meeting::Member> Meeting::Friends() const {
  std::lock_guard lock(mutex_);
  std::vector<Member> members;
  for (const auto& [member, it] : friends_)
    if (it.Reached()) members.push_back(member);
  return members;
}

std::optional<Meeting::Member> Meeting::RoomHost() const {
  std::lock_guard lock(mutex_);
  return side_ == Side::kHost ? std::optional(me_) : host_;
}

bool Meeting::Hosting() const {
  std::lock_guard lock(mutex_);
  return side_ == Side::kHost;
}

bool Meeting::Direct(const Member& member) const {
  std::lock_guard lock(mutex_);
  const auto at = friends_.find(member);
  return at != friends_.end() && at->second.best;
}

bool Meeting::RoomOpen() const {
  std::lock_guard lock(mutex_);
  return places_version_ && !room_left_ && std::ranges::any_of(brokers_, [](const auto& broker) { return broker->state == Broker::State::kUp; });
}

bool Meeting::FriendHere() const {
  std::lock_guard lock(mutex_);
  return !friends_.empty();
}

bool Meeting::Linked() const {
  std::lock_guard lock(mutex_);
  return side_ == Side::kGuest ? HostReached() : std::ranges::any_of(friends_, [](const auto& it) { return it.second.best.has_value(); });
}

bool Meeting::RoomLeft() const {
  std::lock_guard lock(mutex_);
  return room_left_;
}

Trouble Meeting::Why() const {
  std::lock_guard lock(mutex_);
  if (side_ == Side::kGuest ? HostReached() : std::ranges::any_of(friends_, [](const auto& it) { return it.second.best.has_value(); }))
    return Trouble::kNone;
  if (const auto cut = std::ranges::find_if(friends_, [](const auto& it) { return it.second.no_route; }); cut != friends_.end()) {
    const bool mine = PortPerFriend(places_), theirs = PortPerFriend(cut->second.all_places);
    return mine == theirs ? Trouble::kNoRoute : mine ? Trouble::kMyNetwork : Trouble::kFriendNetwork;
  }
  const auto waited = Clock::now() - started_;
  const bool met = std::ranges::any_of(brokers_, [](const auto& broker) { return broker->state == Broker::State::kUp; });
  const bool seen = std::ranges::any_of(stun_, [](const Stun& s) { return s.seen.has_value(); });
  if (!met && waited > kNoMeetingAfter) return seen ? Trouble::kNoMeeting : Trouble::kNoNetwork;
  if (side_ == Side::kGuest && friends_.empty() && waited > kNobodyAfter) return Trouble::kNobody;
  return Trouble::kNone;
}

}  // namespace gtav::online
