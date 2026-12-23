// clang++ -std=c++20 -I app/src tools/tests/hud_layer_rule_test.cpp -o /tmp/hud_layer_rule_test && /tmp/hud_layer_rule_test
#include "renut_engine/gpu/render/hud_layer_rule.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace renut::gpu;

namespace {

constexpr uint32_t Word(uint32_t source, uint32_t kept, uint32_t op = 0) { return source | op << 5 | kept << 8 | 0x00010000u; }

static_assert(HudBlendOf(Word(6, 7), 0xF) == HudBlend::kHeld);
static_assert(HudBlendOf(Word(1, 7), 0xF) == HudBlend::kHeld);
static_assert(HudBlendOf(Word(6, 7), 0x7) == HudBlend::kHeld);
static_assert(HudBlendOf(Word(6, 1), 0xF) == HudBlend::kHeld);
static_assert(HudBlendOf(Word(1, 0), 0xF) == HudBlend::kUnknown);
static_assert(HudBlendOf(Word(1, 0), 0x8) == HudBlend::kNothing);
static_assert(HudBlendOf(Word(1, 0), 0x0) == HudBlend::kNothing);
static_assert(HudBlendOf(Word(8, 0), 0xF) == HudBlend::kUnknown);
static_assert(HudBlendOf(Word(0, 4), 0xF) == HudBlend::kUnknown);
static_assert(HudBlendOf(Word(6, 7), 0x3) == HudBlend::kUnknown);
static_assert(HudBlendOf(Word(1, 1, 2), 0xF) == HudBlend::kUnknown);
static_assert(HudLayerBlendControl(Word(6, 7)) == (6u | 7u << 8 | 1u << 16 | 7u << 24));
static_assert(HudLayerBlendControl(Word(6, 1)) == (6u | 1u << 8 | 0u << 16 | 1u << 24));

float Factor(uint32_t factor, float colour, float alpha) {
  switch (factor) {
    case 0: return 0.0f;
    case 1: return 1.0f;
    case 4: return colour;
    case 5: return 1.0f - colour;
    case 6: return alpha;
    case 7: return 1.0f - alpha;
  }
  std::abort();
}

float Rounded(float v) { return std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f) / 255.0f; }

}  // namespace

int main() {
  std::mt19937 random(1);
  const auto unit = [&] { return std::uniform_real_distribution<float>(0.0f, 1.0f)(random); };
  constexpr uint32_t kBlends[] = {Word(6, 7), Word(1, 7), Word(6, 1), Word(4, 7), Word(5, 7)};
  constexpr int kDrawn = 4, kTries = 200000;
  float largest = 0.0f;
  for (int i = 0; i < kTries; ++i) {
    const float before = unit();
    float target = before, layer = 0.0f, covered = 0.0f;
    bool bright = false;
    for (int d = 0; d < kDrawn; ++d) {
      const uint32_t word = kBlends[random() % std::size(kBlends)], own = HudLayerBlendControl(word);
      const float alpha = unit(), colour = (word & 31u) == 1u ? unit() * alpha : unit() * 0.25f;
      const float source = Factor(word & 31u, colour, alpha), kept = Factor((word >> 8) & 31u, colour, alpha);
      target = colour * source + target * kept;
      bright = bright || target > 1.0f;
      layer = Rounded(colour * source + layer * kept);
      covered = Rounded(alpha * Factor((own >> 16) & 31u, alpha, alpha) + covered * Factor((own >> 24) & 31u, alpha, alpha));
    }
    if (bright) continue;
    const float shown = Rounded(layer + Rounded(before) * (1.0f - covered));
    largest = std::max(largest, std::abs(shown - Rounded(target)) * 255.0f);
  }
  constexpr float kLevels = 3.0f;
  std::printf("%d draws over each other: at most %.0f levels of 255 apart\n", kDrawn, largest);
  return largest <= kLevels ? 0 : 1;
}
