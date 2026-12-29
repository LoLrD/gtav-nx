#include "online_saves.h"

#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "online_copies.h"
#include "online_files.h"
#include "online_stats.h"

#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kLoad = At(0x076D7C0);
constexpr uint32_t kSave = At(0x076DA58);
constexpr uint32_t kStatSave = At(0x0CEF030), kBuyItem = At(0x0CA9460), kInJob = At(0x0CDCDD0);
constexpr uint32_t kSaveUnthrottled = 22;
constexpr uint32_t kSlots = At(0x1B71188);
constexpr uint32_t kSlotsDue = 4, kSlotsWanted = 12, kSlotsAtOnce = 28;
constexpr uint32_t kSlotsUnread = 88, kSlotBeingRead = 92, kSlotsFailed = 100;
constexpr uint32_t kProfile = At(0x19F6540), kSetProfileNumber = At(0x0271DA8);
constexpr uint32_t kSaveTimes[] = {921, 922, 923, 924, 931, 932};
constexpr auto kKeepEvery = std::chrono::seconds(60), kCharacterEvery = std::chrono::seconds(180);
constexpr auto kAfterPurchase = std::chrono::seconds(1), kAskAgain = std::chrono::seconds(5);
constexpr uint32_t kPath = At(0x1B2ADE8);
constexpr uint32_t kBusy = At(0x1B2AD98);
constexpr uint32_t kLoadResult = At(0x1B2AD9C);
constexpr uint32_t kCharacterBuffer = At(0x1919FF0);
constexpr uint32_t kCommonBuffer = At(0x191A018);
constexpr uint32_t kBufferData = 16, kBufferSize = 28;

constexpr uint32_t kStatus = 4, kStep = 16, kBuffer = 20;
constexpr uint32_t kLoadRequest = 24, kSaveRequest = 32;
constexpr uint32_t kRequestCode = 4, kReplyData = 12, kReplyRoom = 16, kReplySize = 20, kReplyFlags = 24;
constexpr uint32_t kReplyNotOwned = 2;

constexpr uint32_t kLoading = 4;
constexpr uint32_t kFailed = 2, kSucceeded = 3;
constexpr uint32_t kFound = 200, kMissing = 404;

PPCFunc* g_load = nullptr;
PPCFunc* g_save = nullptr;
PPCFunc* g_stat_save = nullptr;
PPCFunc* g_buy_item = nullptr;
PPCFunc* g_in_job = nullptr;
std::chrono::steady_clock::time_point g_kept{}, g_character_due{};
uint32_t g_reply = 0;
std::map<uint32_t, gtav::online::SavedFile> g_read;
std::vector<char> g_read_stats;
std::optional<std::string> g_brought_back;

void PutWord(uint8_t* base, uint32_t at, uint32_t value) {
  Put(Host(base, at), value);
  Mark(base, at, 4);
}

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

std::filesystem::path OnlineFolder() { return rex::Runtime::instance()->user_data_root() / "online"; }

std::filesystem::path FileOf(uint8_t* base) {
  const char* name = reinterpret_cast<const char*>(Host(base, kPath));
  return OnlineFolder() / std::string(name, strnlen(name, 64));
}

std::string Today() {
  const std::time_t now = std::time(nullptr);
  char text[sizeof("2026-12-28")];
  std::strftime(text, sizeof(text), "%Y-%m-%d", std::localtime(&now));
  return text;
}

void ForgetSaveTimes(PPCContext& ctx, uint8_t* base) {
  const PPCContext saved = ctx;
  PPCFunc* const set = rex::system::kernel_state()->function_dispatcher()->GetFunction(kSetProfileNumber);
  for (const uint32_t number : kSaveTimes) {
    ctx.r1.u32 = (saved.r1.u32 - 512) & ~15u;
    ctx.r3.u64 = Word(base, kProfile);
    ctx.r4.u64 = number;
    ctx.r5.u64 = 0;
    rex::ppc::CallGuest(set, ctx, base);
  }
  ctx = saved;
}

void KeepCopy(uint8_t* base) {
  if (g_read.empty()) return;
  const auto read = std::exchange(g_read, {});
  std::vector<char> stats = std::exchange(g_read_stats, {});
  const uint32_t bad = Word(base, kSlots + kSlotsUnread) | Word(base, kSlots + kSlotsFailed);
  std::vector<gtav::online::SavedFile> files;
  for (const auto& [slot, file] : read) {
    if (bad >> slot & 1) {
      REXLOG_WARN("[online] {}: the game did not take it, no copy today", file.name);
      return;
    }
    files.push_back(file);
  }
  if (!read.rbegin()->first) return;
  if (stats.empty()) {
    REXLOG_WARN("[online] the server stats were not read whole, no copy today");
    return;
  }
  files.push_back({"server_stats.bin", std::move(stats)});
  gtav::online::KeepCharacterCopy(OnlineFolder(), files, Today());
}

void Finish(uint8_t* base, uint32_t request, uint32_t status, uint32_t code) {
  PutWord(base, request + kRequestCode, code);
  PutWord(base, request, status);
}

void AnswerLoad(uint8_t* base, uint32_t op) {
  const uint32_t request = op + kLoadRequest;
  const std::filesystem::path path = FileOf(base);
  const std::vector<char> data = gtav::online::ReadWhole(path);
  PutWord(base, op + kStep, 1);
  PutWord(base, op + kStatus, 1);
  PutWord(base, kLoadResult, 0);
  if (data.empty()) {
    Finish(base, request, kFailed, kMissing);
    REXLOG_INFO("[online] {}: no save yet", path.filename().string());
    return;
  }
  auto* memory = rex::system::kernel_memory();
  if (g_reply) memory->SystemHeapFree(g_reply);
  g_reply = memory->SystemHeapAlloc(uint32_t(data.size()));
  std::memcpy(Host(base, g_reply), data.data(), data.size());
  Mark(base, g_reply, uint32_t(data.size()));
  PutWord(base, request + kReplyData, g_reply);
  PutWord(base, request + kReplyRoom, uint32_t(data.size()));
  PutWord(base, request + kReplySize, uint32_t(data.size()));
  PutWord(base, request + kReplyFlags, Word(base, request + kReplyFlags) | kReplyNotOwned);
  Finish(base, request, kSucceeded, kFound);
  g_read[Word(base, kSlots + kSlotBeingRead)] = {path.filename().string(), data};
  REXLOG_INFO("[online] {}: read {} bytes", path.filename().string(), data.size());
}

void AnswerSave(uint8_t* base, uint32_t op) {
  const uint32_t buffer = Word(base, op + kBuffer) == 1 ? kCharacterBuffer : kCommonBuffer;
  const uint32_t data = Word(base, buffer + kBufferData), size = Word(base, buffer + kBufferSize);
  const std::filesystem::path path = FileOf(base);
  if (!gtav::online::WriteWhole(path, {reinterpret_cast<const char*>(Host(base, data)), size}))
    return Finish(base, op + kSaveRequest, kFailed, 0);
  Finish(base, op + kSaveRequest, kSucceeded, kFound);
  REXLOG_INFO("[online] {}: wrote {} bytes", path.filename().string(), size);
}

void Load(PPCContext& ctx, uint8_t* base) {
  const uint32_t op = ctx.r3.u32;
  const bool asks = gtav::online::Active() && Word(base, op + kStep) == 0 && Word(base, kBusy) == 0;
  rex::ppc::CallGuest(g_load, ctx, base);
  if (asks && Word(base, kBusy) == kLoading) AnswerLoad(base, op);
}

void Save(PPCContext& ctx, uint8_t* base) {
  const uint32_t op = ctx.r3.u32;
  const bool sends = gtav::online::Active() && Word(base, op + kStep) == 4;
  rex::ppc::CallGuest(g_save, ctx, base);
  if (!sends || Word(base, op + kStep) != 5) return;
  AnswerSave(base, op);
  gtav::online::SaveServerStats(ctx, base);
}

bool HurrySave(uint8_t* base) {
  const uint32_t wanted = Word(base, kSlots + kSlotsWanted);
  if (wanted) PutWord(base, kSlots + kSlotsAtOnce, Word(base, kSlots + kSlotsAtOnce) | wanted);
  return wanted;
}

void StatSave(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  rex::ppc::CallGuest(g_stat_save, ctx, base);
  if (!gtav::online::Active() || !Word(base, Word(base, call))) return;
  const auto now = std::chrono::steady_clock::now();
  g_character_due = HurrySave(base) ? now + kCharacterEvery : now;
  gtav::online::SaveServerStats(ctx, base);
}

void BuyItem(PPCContext& ctx, uint8_t* base) {
  rex::ppc::CallGuest(g_buy_item, ctx, base);
  g_character_due = std::min(g_character_due, std::chrono::steady_clock::now() + kAfterPurchase);
}

void SaveCharacter(PPCContext& ctx, uint8_t* base) {
  const auto now = std::chrono::steady_clock::now();
  if (now < g_character_due || gtav::script::Call(ctx, base, g_in_job, {0}) & 0xFF) return;
  gtav::script::Call(ctx, base, g_stat_save, {0, 0, kSaveUnthrottled});
  const bool taken = HurrySave(base);
  g_character_due = now + (taken ? kCharacterEvery : kAskAgain);
  if (!taken) return;
  PutWord(base, kSlots + kSlotsDue, 0);
  gtav::online::SaveServerStats(ctx, base);
}

}  // namespace

namespace gtav::online {

void BringBack(PPCContext& ctx, uint8_t* base) {
  g_read.clear();
  g_read_stats.clear();
  g_character_due = std::chrono::steady_clock::now() + kCharacterEvery;
  g_brought_back = BringCharacterBack(OnlineFolder());
  if (g_brought_back) ForgetSaveTimes(ctx, base);
}

void NoteStats(std::vector<char> data) { g_read_stats = std::move(data); }

std::optional<std::string> BroughtBack() { return std::exchange(g_brought_back, std::nullopt); }

void KeepProgress(PPCContext& ctx, uint8_t* base) {
  KeepCopy(base);
  SaveCharacter(ctx, base);
  const auto now = std::chrono::steady_clock::now();
  if (now - g_kept < kKeepEvery) return;
  g_kept = now;
  SaveServerStats(ctx, base);
}

bool HasCharacter() {
  const auto folder = CharacterFolder(OnlineFolder());
  if (!std::filesystem::exists(folder)) return false;
  return std::ranges::any_of(std::filesystem::directory_iterator(folder), [](const auto& file) {
    const std::string name = file.path().filename().string();
    return name.starts_with("save_char") && !name.ends_with(".new");
  });
}

void InstallSaves() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_load = dispatcher->GetFunction(kLoad);
  g_save = dispatcher->GetFunction(kSave);
  dispatcher->SetFunction(kLoad, &Load);
  dispatcher->SetFunction(kSave, &Save);
  g_stat_save = dispatcher->GetFunction(kStatSave);
  dispatcher->SetFunction(kStatSave, &StatSave);
  g_buy_item = dispatcher->GetFunction(kBuyItem);
  dispatcher->SetFunction(kBuyItem, &BuyItem);
  g_in_job = dispatcher->GetFunction(kInJob);
}

}  // namespace gtav::online
