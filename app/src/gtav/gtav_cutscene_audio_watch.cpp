#include <rex/cvar.h>
#include <rex/logging.h>

#include <chrono>
#include <cstdint>

REXCVAR_DEFINE_BOOL(gtav_watch_cutscene_audio, false, "GTAV",
                    "Log the cutscene audio entity's state (83A320F8 +5068), its deferred release flag (+5072) and its "
                    "two stream slots' position and end while a release is deferred: whether a stream that played to "
                    "its end is ever released");

namespace {

constexpr uint32_t kAudio = 0x83A320F8;
constexpr uint32_t kStreamSlots = 0x83A320C0 + 10296;

uint32_t Load32(const uint8_t* base, uint32_t a) {
  const uint8_t* p = base + a;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

struct Slot {
  int32_t index;
  uint32_t stream, pos, end;
};

Slot ReadSlot(const uint8_t* base, uint32_t field) {
  Slot s{int32_t(Load32(base, kAudio + field)), 0, 0, 0};
  if (s.index < 0 || s.index > 1) return s;
  s.stream = Load32(base, kStreamSlots + 4 * uint32_t(s.index));
  if (s.stream < 0xC0000000u || s.stream >= 0xE0000000u) return s;
  s.pos = Load32(base, s.stream + 124);
  s.end = Load32(base, s.stream + 136);
  return s;
}

uint32_t g_state = ~0u;
uint8_t g_deferred = 0xFF;
std::chrono::steady_clock::time_point g_next_wait_line{};

}  // namespace

void GtavWatchCutsceneAudio(const uint8_t* base) {
  if (!REXCVAR_GET(gtav_watch_cutscene_audio)) return;
  const uint32_t state = Load32(base, kAudio + 5068);
  const uint8_t deferred = base[kAudio + 5072];
  const auto now = std::chrono::steady_clock::now();
  const bool changed = state != g_state || deferred != g_deferred;
  const bool waiting = state == 5 && deferred;
  if (!changed && !(waiting && now >= g_next_wait_line)) return;
  g_state = state;
  g_deferred = deferred;
  g_next_wait_line = now + std::chrono::seconds(2);
  const Slot a = ReadSlot(base, 5044), b = ReadSlot(base, 5048);
  REXLOG_INFO("[cuts] audio state {} deferred {} | slot {} stream {:08X} pos {} end {} | slot {} stream {:08X} pos {} end {}",
              state, deferred, a.index, a.stream, a.pos, a.end, b.index, b.stream, b.pos, b.end);
}
