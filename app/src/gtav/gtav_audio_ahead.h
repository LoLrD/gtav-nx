#pragma once

#include <cstdint>

namespace gtav {
void AudioTickStarts(const uint8_t* base, uint32_t mixer);
void AudioSourcesStart(const uint8_t* base, uint32_t mixer, bool (*rests)(uint16_t buffer));
void AudioSourceStarts(const uint8_t* base, uint32_t source);
void AudioGainsAhead(const uint8_t* base, uint32_t voice);
uint32_t AudioNextVoice(const uint8_t* base, uint32_t mixer, uint32_t voice);
void AudioSamplesAhead(const uint8_t* base, uint32_t buffer);
}  // namespace gtav
