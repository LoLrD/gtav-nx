#pragma once

#include <cstdint>

namespace gtav {

constexpr uint32_t kSoundControlMs = 33;
constexpr uint32_t kSoundLookaheadMs = 2 * kSoundControlMs;

struct SoundStarts {
  uint32_t beats, late, worst_ms, taken_back;
};

SoundStarts TakeSoundStarts();

}
