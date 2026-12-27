#pragma once
// From mw3nx (https://github.com/dxmxlxtxxn/mw3nx, commit 1ed93750), GPL-3.0, whose Switch layer comes from
// bo2-360-nx by AlvaroEPena (GPL-3.0). Changed for GTA V: only the MQTT 3.1.1 part of relay_wire.h is kept.

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace gtav::online::mqtt {

inline void Put16(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v >> 8));
  out.push_back(uint8_t(v));
}


enum Type : uint8_t {
  kConnect = 1, kConnack = 2, kPublish = 3, kSubscribe = 8, kSuback = 9, kPingreq = 12, kPingresp = 13, kDisconnect = 14
};

inline void PutString(std::vector<uint8_t>& out, std::string_view text) {
  Put16(out, uint32_t(text.size()));
  out.insert(out.end(), text.begin(), text.end());
}

// The fixed header (type and flags, the remaining length) before body.
inline std::vector<uint8_t> Packet(uint8_t first, const std::vector<uint8_t>& body) {
  std::vector<uint8_t> out = {first};
  size_t length = body.size();
  do {
    uint8_t byte = uint8_t(length % 128);
    length /= 128;
    if (length) byte |= 0x80;
    out.push_back(byte);
  } while (length);
  out.insert(out.end(), body.begin(), body.end());
  return out;
}

// CONNECT with a clean session. A non-empty will_topic adds a will: an empty retained message there, which the broker
// posts if the connection dies without a DISCONNECT (it clears a host's retained endpoints).
inline std::vector<uint8_t> Connect(std::string_view client_id, uint16_t keep_alive_s, std::string_view will_topic = {}) {
  std::vector<uint8_t> body;
  PutString(body, "MQTT");
  body.push_back(4);  // protocol level 3.1.1
  uint8_t flags = 0x02;  // clean session
  if (!will_topic.empty()) flags |= 0x04 | 0x20;  // will, will retain, will QoS 0
  body.push_back(flags);
  Put16(body, keep_alive_s);
  PutString(body, client_id);
  if (!will_topic.empty()) {
    PutString(body, will_topic);
    PutString(body, "");
  }
  return Packet(kConnect << 4, body);
}

inline std::vector<uint8_t> Subscribe(uint16_t packet_id, std::string_view topic) {
  std::vector<uint8_t> body;
  Put16(body, packet_id);
  PutString(body, topic);
  body.push_back(0);  // QoS 0
  return Packet(kSubscribe << 4 | 0x02, body);
}

inline std::vector<uint8_t> Publish(std::string_view topic, const uint8_t* payload, size_t size, bool retain) {
  std::vector<uint8_t> body;
  PutString(body, topic);
  body.insert(body.end(), payload, payload + size);
  return Packet(uint8_t(kPublish << 4 | (retain ? 1 : 0)), body);
}

inline std::vector<uint8_t> PingReq() { return {kPingreq << 4, 0}; }
inline std::vector<uint8_t> Disconnect() { return {kDisconnect << 4, 0}; }

struct Parsed {
  uint8_t type = 0, flags = 0;
  const uint8_t* body = nullptr;
  size_t body_size = 0;
};

// One whole packet at the start of data: the bytes it takes (> 0), 0 when more bytes are needed, -1 when malformed.
inline long Parse(const uint8_t* data, size_t size, Parsed& out, size_t max_packet = 64 * 1024) {
  if (size < 2) return 0;
  size_t length = 0, at = 1;
  for (int shift = 0;; shift += 7) {
    if (at >= size) return 0;
    if (shift > 21) return -1;
    const uint8_t byte = data[at++];
    length |= size_t(byte & 0x7F) << shift;
    if (!(byte & 0x80)) break;
  }
  if (length > max_packet) return -1;
  if (size - at < length) return 0;
  out.type = data[0] >> 4;
  out.flags = data[0] & 15;
  out.body = data + at;
  out.body_size = length;
  return long(at + length);
}

// A PUBLISH's topic and payload.
inline bool ReadPublish(const Parsed& p, std::string_view& topic, const uint8_t*& payload, size_t& payload_size) {
  if (p.type != kPublish || p.body_size < 2) return false;
  const size_t topic_size = size_t(p.body[0]) << 8 | p.body[1];
  size_t at = 2 + topic_size;
  if (at > p.body_size) return false;
  topic = std::string_view(reinterpret_cast<const char*>(p.body + 2), topic_size);
  if ((p.flags >> 1) & 3) at += 2;  // a packet identifier (QoS 1 or 2)
  if (at > p.body_size) return false;
  payload = p.body + at;
  payload_size = p.body_size - at;
  return true;
}

}  // namespace gtav::online::mqtt
