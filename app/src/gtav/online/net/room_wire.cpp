#include "room_wire.h"

#include <algorithm>

namespace gtav::online::room_wire {
namespace {

constexpr std::string_view kSalt = "gtavnx room 1", kRoot = "gtavnx/2/";
constexpr uint32_t kCost = 32768, kBlock = 8;
constexpr uint8_t kPostVersion = 1;
constexpr size_t kNonceBytes = 12, kNumberBytes = 8;
constexpr size_t kPostPlain = 2 + sizeof(SessionId) + 6 * kMostPlaces;
constexpr size_t kPostBytes = 1 + kNonceBytes + kPostPlain + seal::kTagBytes;

std::string_view Name(Side side) { return side == Side::kHost ? "/h" : "/j"; }

seal::Nonce NonceOf(uint64_t number) {
  seal::Nonce nonce{};
  for (size_t i = 0; i < kNumberBytes; ++i) nonce[4 + i] = uint8_t(number >> (8 * i));
  return nonce;
}

}  // namespace

Room Enter(std::string_view code) {
  const seal::Bytes secret = seal::Scrypt(seal::Of(code), seal::Of(kSalt), kCost, kBlock, 48);
  Room room;
  room.topic = kRoot;
  for (size_t i = 0; i < 16; ++i)
    for (const int half : {secret[i] >> 4, secret[i] & 15}) room.topic += "0123456789abcdef"[half];
  std::copy(secret.begin() + 16, secret.end(), room.key.begin());
  return room;
}

std::string TopicOf(const Room& room, Side side) { return room.topic + std::string(Name(side)); }

seal::Bytes ClosePost(const Room& room, const Post& post) {
  std::array<uint8_t, kPostPlain> plain{};
  plain[0] = uint8_t(post.side);
  plain[1] = uint8_t(std::min(post.places.size(), kMostPlaces));
  std::copy(post.session.begin(), post.session.end(), plain.begin() + 2);
  uint8_t* at = plain.data() + 2 + post.session.size();
  for (size_t i = 0; i < plain[1]; ++i, at += 6) {
    const Place& place = post.places[i];
    for (int k = 0; k < 4; ++k) at[k] = uint8_t(place.ip >> (24 - 8 * k));
    at[4] = uint8_t(place.port >> 8), at[5] = uint8_t(place.port);
  }
  seal::Nonce nonce;
  seal::Random(nonce);
  seal::Bytes out = {kPostVersion};
  out.insert(out.end(), nonce.begin(), nonce.end());
  const seal::Bytes sealed = seal::Close(room.key, nonce, seal::Of(Name(post.side)), plain);
  out.insert(out.end(), sealed.begin(), sealed.end());
  return out;
}

std::optional<Post> OpenPost(const Room& room, Side side, seal::View data) {
  if (data.size() != kPostBytes || data[0] != kPostVersion) return std::nullopt;
  seal::Nonce nonce;
  std::copy_n(data.begin() + 1, nonce.size(), nonce.begin());
  const auto plain = seal::Open(room.key, nonce, seal::Of(Name(side)), data.subspan(1 + kNonceBytes));
  if (!plain || (*plain)[0] != uint8_t(side) || (*plain)[1] > kMostPlaces) return std::nullopt;
  Post post{side, {}, {}};
  std::copy_n(plain->begin() + 2, post.session.size(), post.session.begin());
  const uint8_t* at = plain->data() + 2 + post.session.size();
  for (size_t i = 0; i < (*plain)[1]; ++i, at += 6)
    post.places.push_back({uint32_t(at[0]) << 24 | uint32_t(at[1]) << 16 | uint32_t(at[2]) << 8 | at[3],
                           uint16_t(at[4] << 8 | at[5])});
  return post;
}

Channel::Channel(const Room& room, Side mine, const SessionId& host, const SessionId& guest) {
  seal::Bytes both(host.begin(), host.end());
  both.insert(both.end(), guest.begin(), guest.end());
  const seal::Key from_host = seal::Derive(room.key, "from the host", both);
  const seal::Key from_guest = seal::Derive(room.key, "from the guest", both);
  out_ = mine == Side::kHost ? from_host : from_guest;
  in_ = mine == Side::kHost ? from_guest : from_host;
}

seal::Bytes Channel::Close(seal::View plain) {
  const uint64_t number = ++sent_;
  seal::Bytes out;
  for (size_t i = 0; i < kNumberBytes; ++i) out.push_back(uint8_t(number >> (56 - 8 * i)));
  const seal::Bytes sealed = seal::Close(out_, NonceOf(number), {}, plain);
  out.insert(out.end(), sealed.begin(), sealed.end());
  return out;
}

std::optional<seal::Bytes> Channel::Open(seal::View data) {
  if (data.size() < kNumberBytes + seal::kTagBytes) return std::nullopt;
  uint64_t number = 0;
  for (size_t i = 0; i < kNumberBytes; ++i) number = number << 8 | data[i];
  if (!number || Seen(number)) return std::nullopt;
  auto plain = seal::Open(in_, NonceOf(number), {}, data.subspan(kNumberBytes));
  if (plain) Note(number), ++came_;
  return plain;
}

bool Channel::Seen(uint64_t number) const {
  if (number > newest_) return false;
  if (newest_ - number >= kWindow) return true;
  return seen_[number % kWindow / 64] >> (number % 64) & 1;
}

void Channel::Note(uint64_t number) {
  if (number > newest_) {
    if (number - newest_ >= kWindow) seen_ = {};
    else
      for (uint64_t gone = newest_ + 1; gone < number; ++gone) seen_[gone % kWindow / 64] &= ~(1ull << (gone % 64));
    newest_ = number;
  }
  seen_[number % kWindow / 64] |= 1ull << (number % 64);
}

}  // namespace gtav::online::room_wire
