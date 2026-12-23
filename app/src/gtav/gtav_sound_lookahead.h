#pragma once

#include <cstdint>

namespace gtav {

constexpr uint32_t kSoundLookaheadMs = 66;

struct SoundStarts {
  uint32_t beats, late, worst_ms, taken_back;
};

SoundStarts TakeSoundStarts();

}
