#include "gtav_units.h"

#include "gtav_guest.h"
#include "gtav_units_text.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/ppc.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>

REXCVAR_DEFINE_INT32(gtav_units, 0, "GTAV",
                     "Units of distance, height and speed: 0 = by the game's language (miles in English, kilometers in "
                     "the others), 1 = kilometers, 2 = miles. Applied immediately.")
    .range(0, 2);

namespace gtav::units {

namespace {

constexpr int kKilometers = 1, kMiles = 2;
constexpr uint32_t kFrench = 1;

constexpr uint32_t kLanguage = 0x839F61A8;
constexpr uint32_t kThreadSlot = 308, kThreadScript = 176;

constexpr std::array<uint32_t, 3> kChooseByLanguage = {Joaat("golf"), Joaat("golf_mp"), Joaat("epsdesert")};
constexpr std::array<uint32_t, 2> kShowWind = {Joaat("hunting2"), Joaat("hunting_ambient")};

std::mutex g_texts_mutex;
std::array<std::unordered_map<std::string, uint32_t>, 2> g_texts;

uint32_t LanguageForUnits(uint32_t language) {
  const int units = REXCVAR_GET(gtav_units);
  if (units == kMiles) return kEnglish;
  return units == kKilometers && language == kEnglish ? kFrench : language;
}

template <size_t N>
bool Runs(const PPCContext& ctx, uint8_t* base, const std::array<uint32_t, N>& scripts) {
  const uint32_t thread = guest::Get(guest::Host(base, guest::Get(guest::Host(base, ctx.r13.u32)) + kThreadSlot));
  if (!thread) return false;
  const uint32_t script = guest::Get(guest::Host(base, thread + kThreadScript));
  return std::find(scripts.begin(), scripts.end(), script) != scripts.end();
}

uint32_t Kept(const std::string& text, bool metric) {
  std::lock_guard lock(g_texts_mutex);
  const auto [it, added] = g_texts[metric].try_emplace(text, 0);
  if (added) {
    auto* const memory = REX_KERNEL_MEMORY();
    it->second = memory->SystemHeapAlloc(uint32_t(text.size() + 1));
    std::memcpy(memory->TranslateVirtual<uint8_t*>(it->second), text.c_str(), text.size() + 1);
  }
  return it->second;
}

}  // namespace

uint32_t Text(uint8_t* base, uint32_t hash, uint32_t text) {
  const int units = REXCVAR_GET(gtav_units);
  if (!text || (units != kKilometers && units != kMiles)) return text;
  const uint32_t language = guest::Get(guest::Host(base, kLanguage));
  const char* const here = reinterpret_cast<const char*>(guest::Host(base, text));
  const std::optional<std::string> there = TextInUnits(hash, here, language, units == kKilometers);
  return there ? Kept(*there, units == kKilometers) : text;
}

}  // namespace gtav::units

void GtavUnitsLanguage(PPCRegister& language) { language.u64 = gtav::units::LanguageForUnits(language.u32); }

REX_EXTERN(__imp__sub_82239D80);
REX_HOOK_RAW(sub_82239D80) {
  __imp__sub_82239D80(ctx, base);
  if (const int units = REXCVAR_GET(gtav_units)) ctx.r3.u64 = units == gtav::units::kKilometers;
}

REX_EXTERN(__imp__sub_82C88580);
REX_HOOK_RAW(sub_82C88580) {
  using namespace gtav;
  uint8_t* const result = guest::Host(base, guest::Get(guest::Host(base, ctx.r3.u32)));
  __imp__sub_82C88580(ctx, base);
  if (REXCVAR_GET(gtav_units) == 0 || !units::Runs(ctx, base, units::kChooseByLanguage)) return;
  const uint32_t language = guest::Get(result);
  const bool yards = language >= units::kKorean && language <= units::kJapanese;
  guest::Put(result, units::LanguageForUnits(yards ? units::kEnglish : language));
}

REX_EXTERN(__imp__sub_82C874C0);
REX_HOOK_RAW(sub_82C874C0) {
  using namespace gtav;
  uint8_t* const result = guest::Host(base, guest::Get(guest::Host(base, ctx.r3.u32)));
  __imp__sub_82C874C0(ctx, base);
  if (REXCVAR_GET(gtav_units) != units::kKilometers || !units::Runs(ctx, base, units::kShowWind)) return;
  const float wind = std::bit_cast<float>(guest::Get(result)) * float(units::kKilometersInMile);
  guest::Put(result, std::bit_cast<uint32_t>(wind));
}
