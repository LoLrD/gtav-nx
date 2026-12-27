#include "online_saves.h"

#include "../gtav_guest.h"
#include "online_stats.h"

#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kLoad = At(0x076D7C0);
constexpr uint32_t kSave = At(0x076DA58);
constexpr uint32_t kStatSave = At(0x0CEF030);
constexpr uint32_t kSlots = At(0x1B71188);
constexpr uint32_t kSlotsWanted = 12, kSlotsAtOnce = 28;
constexpr auto kKeepEvery = std::chrono::seconds(60);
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
std::chrono::steady_clock::time_point g_kept{};
uint32_t g_reply = 0;

void PutWord(uint8_t* base, uint32_t at, uint32_t value) {
  Put(Host(base, at), value);
  Mark(base, at, 4);
}

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

std::filesystem::path FileOf(uint8_t* base) {
  const char* name = reinterpret_cast<const char*>(Host(base, kPath));
  return rex::Runtime::instance()->user_data_root() / "online" / std::string(name, strnlen(name, 64));
}

void Finish(uint8_t* base, uint32_t request, uint32_t status, uint32_t code) {
  PutWord(base, request + kRequestCode, code);
  PutWord(base, request, status);
}

void AnswerLoad(uint8_t* base, uint32_t op) {
  const uint32_t request = op + kLoadRequest;
  const std::filesystem::path path = FileOf(base);
  std::ifstream file(path, std::ios::binary);
  const std::vector<char> data(std::istreambuf_iterator<char>(file), {});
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
  REXLOG_INFO("[online] {}: read {} bytes", path.filename().string(), data.size());
}

void AnswerSave(uint8_t* base, uint32_t op) {
  const uint32_t buffer = Word(base, op + kBuffer) == 1 ? kCharacterBuffer : kCommonBuffer;
  const uint32_t data = Word(base, buffer + kBufferData), size = Word(base, buffer + kBufferSize);
  const std::filesystem::path path = FileOf(base), fresh = path.string() + ".new";
  std::filesystem::create_directories(path.parent_path());
  {
    std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(Host(base, data)), std::streamsize(size));
    if (!file.flush()) {
      REXLOG_ERROR("[online] {}: cannot write {} bytes", path.string(), size);
      return;
    }
  }
  std::filesystem::rename(fresh, path);
  Finish(base, op + kSaveRequest, kSucceeded, kFound);
  REXLOG_INFO("[online] {}: wrote {} bytes", path.filename().string(), size);
}

void Load(PPCContext& ctx, uint8_t* base) {
  const uint32_t op = ctx.r3.u32;
  const bool asks = gtav::online::Active() && Word(base, op + kStep) == 0 && Word(base, kBusy) == 0;
  g_load(ctx, base);
  if (asks && Word(base, kBusy) == kLoading) AnswerLoad(base, op);
}

void Save(PPCContext& ctx, uint8_t* base) {
  const uint32_t op = ctx.r3.u32;
  const bool sends = gtav::online::Active() && Word(base, op + kStep) == 4;
  g_save(ctx, base);
  if (!sends || Word(base, op + kStep) != 5) return;
  AnswerSave(base, op);
  gtav::online::SaveServerStats(ctx, base);
}

void StatSave(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  g_stat_save(ctx, base);
  if (!gtav::online::Active() || !Word(base, Word(base, call))) return;
  if (const uint32_t wanted = Word(base, kSlots + kSlotsWanted))
    PutWord(base, kSlots + kSlotsAtOnce, Word(base, kSlots + kSlotsAtOnce) | wanted);
  gtav::online::SaveServerStats(ctx, base);
}

}  // namespace

namespace gtav::online {

void KeepProgress(PPCContext& ctx, uint8_t* base) {
  const auto now = std::chrono::steady_clock::now();
  if (now - g_kept < kKeepEvery) return;
  g_kept = now;
  SaveServerStats(ctx, base);
}

bool HasCharacter() {
  const auto folder = rex::Runtime::instance()->user_data_root() / "online" / "GTA5" / "saves" / "mpstats";
  if (!std::filesystem::exists(folder)) return false;
  return std::ranges::any_of(std::filesystem::directory_iterator(folder), [](const auto& file) {
    return file.path().filename().string().starts_with("save_char");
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
}

}  // namespace gtav::online
