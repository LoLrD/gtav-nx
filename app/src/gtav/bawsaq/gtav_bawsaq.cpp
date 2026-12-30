#include "gtav_bawsaq.h"

#include "../gtav_cheats.h"
#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "gtav_bawsaq_prices.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

REXCVAR_DEFINE_BOOL(gtav_bawsaq, true, "GTAV",
                    "The BAWSAQ stock exchange is open without the publisher's services: the port gives its scripts the prices, "
                    "which follow the date and time of the game")
    .lifecycle(rex::cvar::Lifecycle::kInitOnly);

REX_EXTERN(__imp__sub_82C77DE0);
REX_EXTERN(__imp__sub_82C77DF8);
REX_EXTERN(__imp__sub_82C77E58);
REX_EXTERN(__imp__sub_82C77E70);
REX_EXTERN(__imp__sub_82C77E88);

namespace gtav::bawsaq {

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kIsSignedOnline = At(0xCE9F98), kHasTicket = At(0xCDAA30);
constexpr uint32_t kGetFloat = At(0xD19818);
constexpr uint32_t kStartSynch = At(0xCEF3F8), kSynchPending = At(0xCEF430), kGetHistory = At(0xCEF468);

constexpr uint32_t kResult = 0, kArguments = 8;
constexpr uint32_t kThreadBlock = 308, kScriptName = 104;
constexpr uint32_t kHours = 5, kHourMinutes = 60;
constexpr uint32_t kPricesMissing = 47377;

constexpr std::string_view kScripts[] = {"appinternet", "stock_controller", "lester1"};

constexpr std::string_view kCodes[] = {
    "AMU", "BDG", "BFA", "BIN", "BTR", "BLE", "BRU", "CNT", "CRE", "DGP", "WAP", "FAC", "FRT",
    "LSC", "LST", "LTD", "MAI", "PKW", "PIS", "PON", "RON", "SHT", "SPU", "TNK", "WIW", "UMA",
    "VAP", "VOM", "WZL", "WIZ", "ZIT", "SHK", "MOL", "PMP", "GOT", "EYE", "HVY", "SHR", "HAL",
};
static_assert(std::size(kCodes) == kCompanies);

constexpr uint32_t PriceStat(std::string_view code) {
  char name[] = "SM_PRICE_???";
  std::ranges::copy(code, std::end(name) - 1 - code.size());
  return gtav::script::Joaat(std::string_view(name, std::size(name) - 1));
}

constexpr auto kPriceStats = [] {
  std::array<uint32_t, kCompanies> stats{};
  for (uint32_t company = 0; company < kCompanies; ++company) stats[company] = PriceStat(kCodes[company]);
  return stats;
}();

PPCFunc* g_is_signed_online = nullptr;
PPCFunc* g_has_ticket = nullptr;
PPCFunc* g_get_float = nullptr;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

void PutWord(uint8_t* base, uint32_t at, uint32_t value) {
  Put(Host(base, at), value);
  Mark(base, at, 4);
}

uint32_t Argument(uint8_t* base, uint32_t call, uint32_t index) { return Word(base, Word(base, call + kArguments) + 4 * index); }

void Answer(uint8_t* base, uint32_t call, uint32_t value) { PutWord(base, Word(base, call + kResult), value); }

std::optional<uint32_t> CompanyOf(uint32_t stat) {
  const auto at = std::ranges::find(kPriceStats, stat);
  return at == kPriceStats.end() ? std::nullopt : std::optional(uint32_t(at - kPriceStats.begin()));
}

int64_t Now(PPCContext& ctx, uint8_t* base) {
  const auto ask = [&](PPCFunc* clock) { return gtav::script::Call(ctx, base, clock, {}); };
  return GameMinutes(int(ask(__imp__sub_82C77E88)), ask(__imp__sub_82C77E70) + 1, ask(__imp__sub_82C77E58),
                     ask(__imp__sub_82C77DE0), ask(__imp__sub_82C77DF8));
}

void PutPrice(uint8_t* base, uint32_t at, uint32_t company, int64_t minutes) {
  PutWord(base, at, std::bit_cast<uint32_t>(float(PriceAt(company, minutes))));
}

bool AsksForExchange(const PPCContext& ctx, uint8_t* base) {
  const uint32_t thread = Word(base, Word(base, ctx.r13.u32) + kThreadBlock);
  const std::string_view script = reinterpret_cast<const char*>(Host(base, thread + kScriptName));
  return std::ranges::find(kScripts, script) != std::end(kScripts);
}

void IsSignedOnline(PPCContext& ctx, uint8_t* base) {
  if (AsksForExchange(ctx, base)) Answer(base, ctx.r3.u32, 1);
  else rex::ppc::CallGuest(g_is_signed_online, ctx, base);
}

void HasTicket(PPCContext& ctx, uint8_t* base) {
  if (AsksForExchange(ctx, base)) Answer(base, ctx.r3.u32, 1);
  else rex::ppc::CallGuest(g_has_ticket, ctx, base);
}

void StartSynch(PPCContext& ctx, uint8_t* base) {
  REXLOG_INFO("[bawsaq] prices asked for, minute {} of the game's calendar", Now(ctx, base));
  PutWord(base, gtav::cheats::GlobalAddress(kPricesMissing), 0);
  Answer(base, ctx.r3.u32, 1);
}

void SynchPending(PPCContext& ctx, uint8_t* base) { Answer(base, ctx.r3.u32, 0); }

void GetFloat(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  const std::optional<uint32_t> company = CompanyOf(Argument(base, call, 0));
  if (!company) return rex::ppc::CallGuest(g_get_float, ctx, base);
  PutPrice(base, Argument(base, call, 1), *company, Now(ctx, base));
  Answer(base, call, 1);
}

void GetHistory(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  const std::optional<uint32_t> company = CompanyOf(Argument(base, call, 0));
  const uint32_t place = Argument(base, call, 1);
  const bool known = company && place <= kHours;
  if (known) PutPrice(base, Argument(base, call, 2), *company, Now(ctx, base) - int64_t(kHours - place) * kHourMinutes);
  Answer(base, call, known);
}

}  // namespace

void Install() {
  if (!REXCVAR_GET(gtav_bawsaq)) return;
  auto& dispatcher = *rex::system::kernel_state()->function_dispatcher();
  g_is_signed_online = dispatcher.GetFunction(kIsSignedOnline);
  g_has_ticket = dispatcher.GetFunction(kHasTicket);
  g_get_float = dispatcher.GetFunction(kGetFloat);
  dispatcher.SetFunction(kIsSignedOnline, &IsSignedOnline);
  dispatcher.SetFunction(kHasTicket, &HasTicket);
  dispatcher.SetFunction(kGetFloat, &GetFloat);
  dispatcher.SetFunction(kStartSynch, &StartSynch);
  dispatcher.SetFunction(kSynchPending, &SynchPending);
  dispatcher.SetFunction(kGetHistory, &GetHistory);
  REXLOG_INFO("[bawsaq] on");
}

}  // namespace gtav::bawsaq
