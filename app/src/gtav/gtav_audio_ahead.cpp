#include "gtav_audio_ahead.h"

#include <rex/audio/xma/decoder.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>

namespace gtav {
namespace {
constexpr uint32_t kPoolPtr = 0x83D04450;
constexpr uint32_t kSlotStates = 0x83D07AB0;
constexpr uint32_t kFirstVoice = 6688;
constexpr uint32_t kVoiceBytes = 336;
constexpr uint32_t kVoices = 128;
constexpr uint32_t kVoiceCount = 46376;
constexpr uint32_t kSlotCount = 45264;
constexpr uint32_t kSlotTypes = 42188;
constexpr uint32_t kSlotMasks = 39780;
constexpr uint32_t kSlotBase = kSlotMasks + 5480;
constexpr uint32_t kSlotMaskBits = kSlotMasks + 5484;
constexpr uint32_t kSlotBytes = kSlotMasks + 5488;
constexpr uint32_t kSlots = 512;
constexpr uint32_t kWavePlayer = 0x831C9008;
constexpr uint32_t kXmaSource = 0x831BE380;

struct Sources {
  std::array<uint32_t, kSlots> at;
  uint32_t count = 0;
  uint32_t next = 0;
};
Sources g_sources;

uint32_t L32(const uint8_t* base, uint32_t a) {
  uint32_t v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}

uint16_t L16(const uint8_t* base, uint32_t a) {
  uint16_t v;
  std::memcpy(&v, base + a, 2);
  return __builtin_bswap16(v);
}

void Touch(const uint8_t* base, uint32_t a) { __builtin_prefetch(base + a); }

bool InImage(uint32_t a) { return a >= 0x82000000 && a < 0x84000000; }

uint32_t WaveCodec(const uint8_t* base, uint32_t source) {
  const uint32_t table = L32(base, source);
  return InImage(table) && L32(base, table) == kWavePlayer ? L32(base, source + 24) : 0;
}

uint32_t XmaPlayback(const uint8_t* base, uint32_t source) {
  const uint32_t codec = WaveCodec(base, source);
  if (!codec) return 0;
  const uint32_t table = L32(base, codec);
  if (!InImage(table) || L32(base, table + 20) != kXmaSource) return 0;
  return L32(base, codec + 2632 + 40 * (L32(base, codec + 2712) & 1));
}

void TouchSource(const uint8_t* base, uint32_t source) {
  Touch(base, source);
  Touch(base, source + 64);
}

void TouchCodec(const uint8_t* base, uint32_t source) {
  const uint32_t codec = WaveCodec(base, source);
  if (!codec) return;
  Touch(base, codec);
  Touch(base, codec + 2632);
  Touch(base, codec + 2696);
  Touch(base, codec + 2752);
}

void TouchPlayback(const uint8_t* base, uint32_t source) {
  if (const uint32_t playback = XmaPlayback(base, source)) Touch(base, playback);
}

uint32_t XmaContexts(const uint8_t* base, uint32_t source) {
  const uint32_t playback = XmaPlayback(base, source);
  return playback ? L32(base, playback + 8) : 0;
}

void TouchContexts(const uint8_t* base, uint32_t source) {
  const uint32_t contexts = XmaContexts(base, source);
  if (!contexts) return;
  Touch(base, contexts);
  Touch(base, contexts + 64);
}

void TouchDecoder(const uint8_t* base, uint32_t source) {
  const uint32_t contexts = XmaContexts(base, source);
  if (!contexts) return;
  Touch(base, L32(base, contexts + 64));
  rex::audio::XmaDecoder::TouchContext(L16(base, contexts + 80));
}

void LookAhead(const uint8_t* base, uint32_t at) {
  const auto step = [&](uint32_t distance, void (*touch)(const uint8_t*, uint32_t)) {
    if (at + distance < g_sources.count) touch(base, g_sources.at[at + distance]);
  };
  step(5, TouchSource);
  step(4, TouchCodec);
  step(3, TouchPlayback);
  step(2, TouchContexts);
  step(1, TouchDecoder);
}

uint32_t VoiceCount(const uint8_t* base, uint32_t mixer) {
  return std::min(L32(base, mixer + kVoiceCount), kVoices);
}

bool Active(const uint8_t* base, uint32_t voice) { return L32(base, voice + 324) == 1; }
}  // namespace

void AudioTickStarts(const uint8_t* base, uint32_t mixer) {
  const uint32_t voices = VoiceCount(base, mixer);
  const uint32_t slots = L32(base, mixer + kSlotBase), slot_bytes = L32(base, mixer + kSlotBytes);
  for (uint32_t i = 0; i < voices; ++i) Touch(base, mixer + kFirstVoice + kVoiceBytes * i + 324);
  std::array<uint32_t, kVoices> sources;
  uint32_t n = 0;
  for (uint32_t i = 0; i < voices; ++i) {
    const uint32_t voice = mixer + kFirstVoice + kVoiceBytes * i;
    const uint16_t slot = L16(base, voice + 328);
    if (!Active(base, voice) || slot >= kSlots) continue;
    sources[n] = slots + slot * slot_bytes;
    TouchSource(base, sources[n++]);
  }
  for (uint32_t i = 0; i < n; ++i)
    if (const uint32_t codec = WaveCodec(base, sources[i])) Touch(base, codec);
}

void AudioSourcesStart(const uint8_t* base, uint32_t mixer, bool (*rests)(uint16_t buffer)) {
  const uint32_t count = std::min({L32(base, mixer + kSlotCount), L32(base, mixer + kSlotMaskBits), kSlots});
  const uint32_t slots = L32(base, mixer + kSlotBase), slot_bytes = L32(base, mixer + kSlotBytes);
  g_sources.count = g_sources.next = 0;
  for (uint32_t first = 0; first < count; first += 32) {
    for (uint32_t bits = L32(base, mixer + kSlotMasks + first / 8); bits; bits &= bits - 1) {
      const uint32_t slot = first + uint32_t(std::countr_zero(bits));
      if (slot >= count) break;
      if (!L32(base, mixer + kSlotTypes + 4 * slot) || L32(base, kSlotStates + 16 * slot + 4) == 0xFFFFFFFF) continue;
      const uint32_t source = slots + slot * slot_bytes;
      if (!rests(L16(base, source + 4))) g_sources.at[g_sources.count++] = source;
    }
  }
  for (uint32_t i = 0; i < std::min(g_sources.count, 5u); ++i) TouchSource(base, g_sources.at[i]);
  for (uint32_t i = 0; i < std::min(g_sources.count, 4u); ++i) TouchCodec(base, g_sources.at[i]);
}

void AudioSourceStarts(const uint8_t* base, uint32_t source) {
  uint32_t at = g_sources.next;
  while (at < g_sources.count && g_sources.at[at] != source) ++at;
  if (at == g_sources.count) return;
  g_sources.next = at + 1;
  LookAhead(base, at);
}

void AudioGainsAhead(const uint8_t* base, uint32_t voice) {
  if (!Active(base, voice)) return;
  for (uint32_t at = 48; at < 304; at += 64) Touch(base, voice + at);
}

uint32_t AudioNextVoice(const uint8_t* base, uint32_t mixer, uint32_t voice) {
  const uint32_t end = mixer + kFirstVoice + kVoiceBytes * VoiceCount(base, mixer);
  Touch(base, voice + 6 * kVoiceBytes + 324);
  Touch(base, voice + 7 * kVoiceBytes + 324);
  uint32_t next = voice + kVoiceBytes;
  while (next < end && !Active(base, next)) next += kVoiceBytes;
  if (next >= end) return 0;
  for (uint32_t at = 0; at < kVoiceBytes; at += 64) Touch(base, next + at);
  return next;
}

void AudioSamplesAhead(const uint8_t* base, uint32_t buffer) {
  const uint32_t samples = L32(base, L32(base, kPoolPtr) + 1040) + (buffer << 10);
  for (uint32_t at = 0; at < 1024; at += 64) Touch(base, samples + at);
}
}  // namespace gtav
