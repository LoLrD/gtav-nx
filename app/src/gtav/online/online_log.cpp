#include "online_log.h"

#include "../gtav_guest.h"
#include "../gtav_script_call.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <fmt/ranges.h>

#include <array>
#include <bit>
#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

REXCVAR_DEFINE_BOOL(gtav_online_log, false, "GTAV",
                    "Log every request GTA Online makes to the publisher's services and what the port answered");

namespace {

using namespace gtav::guest;
using Clock = std::chrono::steady_clock;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kNewHostTask = At(0x11B2A50);
constexpr uint32_t kCloudFileDone = At(0x100E358);
constexpr uint32_t kSlots = At(0x1B71188);
constexpr uint32_t kProfileStats = At(0x1978788);

struct StatCall {
  uint32_t address;
  std::string_view name;
};
constexpr StatCall kStatCalls[] = {
    {At(0x0CEEFF0), "STAT_LOAD"},          {At(0x0CEF030), "STAT_SAVE"},
    {At(0x0CEEFE0), "STAT_CLEAR_SLOT"},    {At(0x0CEF1B0), "STAT_DELETE_SLOT"},
    {At(0x0CD6E90), "FORCE_CLOUD_DOWNLOAD"}, {At(0x0CCF3C0), "NETWORK_BAIL"},
};
constexpr size_t kStatCallCount = std::size(kStatCalls);
struct Wait {
  uint32_t address;
  std::string_view name;
  bool waiting;
};
constexpr Wait kWaits[] = {
    {At(0x0CEF0C0), "STAT_LOAD_PENDING", true},
    {At(0x0CEF100), "STAT_SAVE_PENDING", true},
    {At(0x0CF5820), "CLOUD_HAS_REQUEST_COMPLETED", false},
    {At(0x0C8B678), "HAS_CLOUD_REQUESTS_FINISHED", false},
    {At(0x0CE1768), "FACEBOOK_HAS_POST_COMPLETED", false},
    {At(0x0CE1340), "IS_COMMERCE_DATA_FETCH_IN_PROGRESS", true},
    {At(0x0CEFD90), "LEADERBOARDS_READ_ANY_PENDING", true},
    {At(0x0D19FC0), "LEADERBOARDS_READ_PENDING", true},
    {At(0x0CDF970), "NETWORK_CLAN_ANY_DOWNLOAD_MEMBERSHIP_PENDING", true},
    {At(0x0CDF930), "NETWORK_CLAN_DOWNLOAD_MEMBERSHIP_PENDING", true},
    {At(0x0CDFCD8), "NETWORK_CLAN_IS_EMBLEM_READY", false},
    {At(0x0CDE570), "NETWORK_GAMERTAG_FROM_HANDLE_PENDING", true},
    {At(0x0CDFD78), "NETWORK_GET_PRIMARY_CLAN_DATA_PENDING", true},
    {At(0x0CF4ED0), "NETWORK_IS_CLOUD_BACKGROUND_SCRIPT_REQUEST_PENDING", true},
    {At(0x0CF4F20), "NETWORK_IS_TUNABLE_CLOUD_REQUEST_PENDING", true},
    {At(0x0CDB818), "NETWORK_IS_GETTING_GAMER_STATUS", true},
    {At(0x0CEC9C0), "SC_PROFANITY_GET_CHECK_IS_PENDING", true},
    {At(0x0CF6138), "UGC_HAS_GET_FINISHED", false},
    {At(0x0CF6C98), "UGC_HAS_MODIFY_FINISHED", false},
    {At(0x0CF6DB0), "UGC_HAS_QUERY_CREATORS_FINISHED", false},
    {At(0x0CF69E8), "UGC_HAS_DESCRIPTION_REQUEST_FINISHED", false},
    {At(0x0CF69A0), "UGC_IS_DESCRIPTION_REQUEST_IN_PROGRESS", true},
    {At(0x0CF59B0), "UGC_HAS_CREATE_FINISHED", false},
    {At(0x0CF60F8), "UGC_IS_GETTING", true},
    {At(0x0CF6C58), "UGC_IS_MODIFYING", true},
    {At(0x0CDCA08), "NETWORK_IS_TRANSITION_MATCHMAKING", true},
    {At(0x0CE0CE8), "NETWORK_IS_TUTORIAL_SESSION_CHANGE_PENDING", true},
    {At(0x0C7E690), "HAS_SCALEFORM_MOVIE_LOADED", false},
    {At(0x0CE6FE0), "IS_PEDHEADSHOT_READY", false},
};
constexpr size_t kWaitCount = std::size(kWaits);
constexpr uint32_t kThisScriptName = At(0x0CEBF48);
constexpr auto kLongWait = std::chrono::seconds(10);
constexpr auto kAskedAgainWithin = std::chrono::seconds(1);
constexpr uint32_t kServices[] = {
    0x131F898, 0x131F8A8, 0x1320620, 0x13206B8, 0x13206C8, 0x13228B8, 0x13228D8, 0x13228E8, 0x13228F8, 0x1322908,
    0x1322918, 0x1322928, 0x1322938, 0x1322948, 0x1322958, 0x1322968, 0x13229E8, 0x13229F8, 0x1322A08, 0x1322A18,
    0x1322A28, 0x1322A38, 0x13231A0, 0x1323210, 0x1323220, 0x13232E0, 0x13232F0, 0x135AC40, 0x135ACB8, 0x135AD30,
    0x135ADA8, 0x135AE20, 0x135AE98, 0x135AF10, 0x135AF80, 0x135AFF8, 0x135B070, 0x135B0E8, 0x135B160, 0x135B1D8,
    0x135B250, 0x135B770, 0x135B990, 0x135D000, 0x135D080, 0x135D4E0, 0x135D4F0, 0x135D668, 0x135FDD8, 0x135FFE0,
    0x1360810, 0x1360820, 0x1360A78, 0x1360C68, 0x1360ED8, 0x1361600, 0x13617C8, 0x1361840, 0x1361850, 0x1361E60,
    0x1361ED8, 0x1363770, 0x1363880, 0x13638F8, 0x1363970, 0x13639E8, 0x1363A60, 0x1365758,
};
constexpr size_t kServiceCount = std::size(kServices);

std::array<PPCFunc*, kServiceCount> g_services;
std::array<uint32_t, kServiceCount> g_calls;
PPCFunc* g_cloud_file_done = nullptr;
std::array<PPCFunc*, kStatCallCount> g_stat_calls;
std::string g_slots;

struct Waiting {
  PPCFunc* was = nullptr;
  Clock::time_point since{}, last{};
  bool said = false;
};
std::array<Waiting, kWaitCount> g_waits;
PPCFunc* g_this_script_name = nullptr;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

template <size_t I>
void ServiceName(PPCContext& ctx, uint8_t* base) {
  rex::ppc::CallGuest(g_services[I], ctx, base);
  if (std::has_single_bit(++g_calls[I]))
    REXLOG_INFO("[online] service {} asked, {} so far: no answer, the port has no network",
                reinterpret_cast<const char*>(Host(base, ctx.r3.u32)), g_calls[I]);
}

void CloudFileDone(PPCContext& ctx, uint8_t* base) {
  const uint32_t event = ctx.r4.u32;
  if (Word(base, event) == 0)
    REXLOG_INFO("[online] cloud file request {}: {}, code {}", int32_t(Word(base, event + 8)),
                *Host(base, event + 12) ? "read" : "failed", int32_t(Word(base, event + 16)));
  rex::ppc::CallGuest(g_cloud_file_done, ctx, base);
}

template <size_t I>
void LogStatCall(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  const uint32_t count = Word(base, call + 4), args = Word(base, call + 8);
  std::vector<int32_t> values;
  for (uint32_t i = 0; i < count; ++i) values.push_back(int32_t(Word(base, args + 4 * i)));
  rex::ppc::CallGuest(g_stat_calls[I], ctx, base);
  const uint32_t result = Word(base, call);
  REXLOG_INFO("[online] {}({}) -> {}; {}", kStatCalls[I].name, fmt::join(values, ", "), result ? int32_t(Word(base, result)) : 0,
              gtav::online::Slots(base));
}

template <size_t I>
void WatchWait(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  Waiting& wait = g_waits[I];
  rex::ppc::CallGuest(wait.was, ctx, base);
  const auto now = Clock::now();
  if ((Word(base, Word(base, call)) != 0) != kWaits[I].waiting) {
    if (wait.said) REXLOG_INFO("[online] {} answered", kWaits[I].name);
    wait = {wait.was};
    return;
  }
  if (now - wait.last > kAskedAgainWithin) {
    wait.since = now;
    wait.said = false;
  }
  wait.last = now;
  if (wait.said || now - wait.since < kLongWait) return;
  wait.said = true;
  const uint32_t script = gtav::script::Call(ctx, base, g_this_script_name, {0});
  REXLOG_INFO("[online] {} waits for {} longer than {} s", reinterpret_cast<const char*>(Host(base, script)),
              kWaits[I].name, kLongWait.count());
}

template <size_t... I>
constexpr std::array<PPCFunc*, kWaitCount> Waits(std::index_sequence<I...>) {
  return {&WatchWait<I>...};
}

template <size_t... I>
constexpr std::array<PPCFunc*, kStatCallCount> StatCalls(std::index_sequence<I...>) {
  return {&LogStatCall<I>...};
}

template <size_t... I>
constexpr std::array<PPCFunc*, kServiceCount> Names(std::index_sequence<I...>) {
  return {&ServiceName<I>...};
}

PPCFunc* g_new_host = nullptr;

void NewHost(PPCContext& ctx, uint8_t* base) {
  static std::string last;
  const uint32_t task = ctx.r3.u32;
  rex::ppc::CallGuest(g_new_host, ctx, base);
  std::string line = fmt::format("step {}, state {}, candidate {} of {}", int32_t(Word(base, task + 100)), Word(base, task + 104),
                                 int32_t(Word(base, task + 1736)), Word(base, task + 1732));
  if (line == last) return;
  last = std::move(line);
  REXLOG_INFO("[online] the game looks for a new host: {}", last);
}

PPCFunc* Replace(uint32_t address, PPCFunc* with) {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  PPCFunc* const was = dispatcher->GetFunction(address);
  dispatcher->SetFunction(address, with);
  return was;
}

}  // namespace

namespace gtav::online {

std::string Slots(uint8_t* base) {
  return fmt::format(
      "slots: to save {:X}, not saved {:X} {}, wanted {:X}, failed {:X} ({} {} {}), loading {} slot {}, "
      "flags {:02X} {:02X}; profile stats: request {}, read {}, failed {}, flags {:02X}",
      Word(base, kSlots + 12), Word(base, kSlots + 36), *Host(base, kProfileStats + 18), Word(base, kSlots + 88),
      Word(base, kSlots + 100), Word(base, kSlots + 104), Word(base, kSlots + 108), Word(base, kSlots + 112),
      *Host(base, kSlots + 116), Word(base, kSlots + 92), *Host(base, kSlots + 372), *Host(base, kSlots + 384),
      Word(base, kProfileStats + 28), Word(base, kProfileStats + 48), *Host(base, kProfileStats + 53),
      *Host(base, kProfileStats + 104));
}

void LogSlots(uint8_t* base) {
  if (!REXCVAR_GET(gtav_online_log)) return;
  std::string slots = Slots(base);
  if (slots == g_slots) return;
  g_slots = std::move(slots);
  REXLOG_INFO("[online] {}", g_slots);
}

void InstallLog() {
  if (!REXCVAR_GET(gtav_online_log)) return;
  static constexpr auto kNames = Names(std::make_index_sequence<kServiceCount>());
  for (size_t i = 0; i < kServiceCount; ++i) g_services[i] = Replace(At(kServices[i]), kNames[i]);
  g_cloud_file_done = Replace(kCloudFileDone, &CloudFileDone);
  g_new_host = Replace(kNewHostTask, &NewHost);
  static constexpr auto kCalls = StatCalls(std::make_index_sequence<kStatCallCount>());
  for (size_t i = 0; i < kStatCallCount; ++i) g_stat_calls[i] = Replace(kStatCalls[i].address, kCalls[i]);
  static constexpr auto kWatches = Waits(std::make_index_sequence<kWaitCount>());
  for (size_t i = 0; i < kWaitCount; ++i) g_waits[i].was = Replace(kWaits[i].address, kWatches[i]);
  g_this_script_name =
      rex::system::kernel_state()->function_dispatcher()->GetFunction(kThisScriptName);
}

}  // namespace gtav::online
