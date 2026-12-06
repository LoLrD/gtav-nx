#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>

#include <fmt/format.h>

#include <chrono>
#include <cstdint>
#include <string>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_watch_cutscene_audio, false, "GTAV",
                    "Log the cutscene audio entity's state (83A320F8 +5068), its deferred release flag (+5072) and its "
                    "two stream slots' position and end every 2 s while it is not idle: whether a stream that played to "
                    "its end is ever released");
REXCVAR_DEFINE_BOOL(gtav_trace_cutscene_audio, false, "GTAV",
                    "Log each stream channel decoder (sub_831BE380) twice a second while it changes: its current, next "
                    "and queued XMA playback slots (+2632, 40 bytes each), their end (+8) and consumed samples (+20); "
                    "and both cutscene stream slots (position +124 in ms, end +136, first 256 bytes) when they change");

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

void DumpStreams(const uint8_t* base) {
  static std::string last;
  std::string line = fmt::format("state {} flag {} slots {} {}", Load32(base, kAudio + 5068), base[kAudio + 5072],
                                 int32_t(Load32(base, kAudio + 5044)), int32_t(Load32(base, kAudio + 5048)));
  for (uint32_t i = 0; i < 2; ++i) {
    const uint32_t st = Load32(base, kStreamSlots + 4 * i);
    line += fmt::format(" | slot{} {:08X}", i, st);
    if (st < 0xC0000000u || st >= 0xE0000000u) continue;
    line += fmt::format(" pos {} end {} |", Load32(base, st + 124), Load32(base, st + 136));
    for (uint32_t o = 0; o < 256; o += 4) line += fmt::format(" {:08X}", Load32(base, st + o));
  }
  if (line == last) return;
  last = line;
  REXLOG_INFO("[cuts] {}", line);
}

}  // namespace

void GtavWatchCutsceneAudio(const uint8_t* base) {
  if (REXCVAR_GET(gtav_trace_cutscene_audio)) DumpStreams(base);
  if (!REXCVAR_GET(gtav_watch_cutscene_audio)) return;
  const uint32_t state = Load32(base, kAudio + 5068);
  const uint8_t deferred = base[kAudio + 5072];
  const auto now = std::chrono::steady_clock::now();
  const bool changed = state != g_state || deferred != g_deferred;
  const bool active = state != 0;
  if (!changed && !(active && now >= g_next_wait_line)) return;
  g_state = state;
  g_deferred = deferred;
  g_next_wait_line = now + std::chrono::seconds(2);
  const Slot a = ReadSlot(base, 5044), b = ReadSlot(base, 5048);
  REXLOG_INFO("[cuts] audio state {} deferred {} | slot {} stream {:08X} pos {} end {} | slot {} stream {:08X} pos {} end {}",
              state, deferred, a.index, a.stream, a.pos, a.end, b.index, b.stream, b.pos, b.end);
}

REX_EXTERN(__imp__sub_831BE380);
REX_HOOK_RAW(sub_831BE380) {
  const uint32_t obj = ctx.r3.u32;
  __imp__sub_831BE380(ctx, base);
  if (!REXCVAR_GET(gtav_trace_cutscene_audio)) return;
  struct Seen {
    uint32_t obj;
    std::chrono::steady_clock::time_point next;
    std::string last;
  };
  static thread_local std::vector<Seen> seen;
  const auto now = std::chrono::steady_clock::now();
  Seen* s = nullptr;
  for (auto& e : seen)
    if (e.obj == obj) s = &e;
  if (!s) {
    seen.push_back({obj, now, {}});
    s = &seen.back();
  }
  if (now < s->next) return;
  s->next = now + std::chrono::milliseconds(500);
  std::string line = fmt::format("cur {} next {} state {} queued {} |", Load32(base, obj + 2712),
                                 Load32(base, obj + 2716), Load32(base, obj + 2720), Load32(base, obj + 2744));
  for (uint32_t i = 0; i < 2; i++) {
    const uint32_t slot = obj + 2632 + i * 40;
    const uint32_t pb = Load32(base, slot);
    const uint32_t hw = pb ? Load32(base, Load32(base, pb + 8) + 64) : 0;
    line += fmt::format(" slot{} pb {:08X} hw {:08X} end {} f12 {} f16 {} pos {} f32 {} |", i, pb, hw,
                        Load32(base, slot + 8), Load32(base, slot + 12), Load32(base, slot + 16),
                        Load32(base, slot + 20), Load32(base, slot + 32));
  }
  if (line == s->last) return;
  s->last = line;
  REXLOG_INFO("[chan] {:08X} {}", obj, line);
}
