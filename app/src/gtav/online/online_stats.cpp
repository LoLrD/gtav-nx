#include "online_stats.h"

#include "../gtav_guest.h"
#include "online_copies.h"
#include "online_files.h"
#include "online_saves.h"

#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <unordered_map>
#include <utility>
#include <vector>

REX_EXTERN(__imp__sub_82FCEE78);

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kStats = At(0x1B71178);
constexpr uint32_t kEntries = 4, kCount = 8, kEntrySize = 8;
constexpr uint32_t kFlags = 4;
constexpr uint32_t kOnServer = 0x10000000, kServerDecides = 0x01000000;
constexpr uint32_t kReadStat = At(0x0CBB1C8);
constexpr uint32_t kWriteStat = At(0x0CBD0B0);
constexpr uint32_t kValueType = 8;
constexpr uint32_t kSendAsked = 17, kSendFailed = 18, kSendState = 104;
constexpr uint8_t kSendWaits = 0x80;

using Row = std::array<uint32_t, 4>;

PPCFunc* g_read = nullptr;
PPCFunc* g_write = nullptr;
std::vector<Row> g_on_disk;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

void PutByte(uint8_t* base, uint32_t at, uint8_t value) {
  *Host(base, at) = value;
  Mark(base, at, 1);
}

std::filesystem::path File() {
  return rex::Runtime::instance()->user_data_root() / "online" / "GTA5" / "saves" / "mpstats" / "server_stats.bin";
}

template <class Fn>
void ForEachServerStat(uint8_t* base, const Fn& fn) {
  const uint32_t entries = Word(base, kStats + kEntries), count = Get16(Host(base, kStats + kCount));
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entry = entries + kEntrySize * i, stat = Word(base, entry + 4);
    if (!stat) continue;
    const uint32_t flags = Word(base, stat + kFlags);
    if ((flags & kOnServer) && (flags & kServerDecides)) fn(Word(base, entry), stat);
  }
}

struct Call {
  PPCContext& ctx;
  uint8_t* base;
  const PPCContext saved = ctx;
  const uint32_t frame = (saved.r1.u32 - 512) & ~15u;
  const uint32_t value = frame + 256, changed = frame + 288;

  ~Call() { ctx = saved; }

  bool operator()(PPCFunc* fn, uint32_t stat) {
    ctx.r1.u32 = frame;
    ctx.r3.u64 = stat;
    ctx.r4.u64 = value;
    ctx.r5.u64 = changed;
    rex::ppc::CallGuest(fn, ctx, base);
    return ctx.r3.u32 & 0xFF;
  }
};

}  // namespace

namespace gtav::online {

bool SaveServerStats(PPCContext& ctx, uint8_t* base) {
  std::vector<Row> rows;
  {
    Call call{ctx, base};
    ForEachServerStat(base, [&](uint32_t name, uint32_t stat) {
      if (!call(g_read, stat)) return;
      rows.push_back({name, Word(base, call.value + kValueType), Word(base, call.value), Word(base, call.value + 4)});
    });
  }
  if (rows == g_on_disk) return true;
  if (!WriteWhole(File(), {reinterpret_cast<const char*>(rows.data()), rows.size() * sizeof(Row)})) return false;
  REXLOG_INFO("[online] server stats: wrote {}", rows.size());
  g_on_disk = std::move(rows);
  return true;
}

void LoadServerStats(PPCContext& ctx, uint8_t* base) {
  std::unordered_map<uint32_t, Row> rows;
  std::vector<char> data = ReadWhole(File());
  for (size_t at = 0; at + sizeof(Row) <= data.size(); at += sizeof(Row)) {
    Row row;
    std::memcpy(row.data(), data.data() + at, sizeof(Row));
    rows.emplace(row[0], row);
  }
  uint32_t asked = 0, taken = 0;
  Call call{ctx, base};
  ForEachServerStat(base, [&](uint32_t name, uint32_t stat) {
    const auto it = rows.find(name);
    ++asked;
    if (it == rows.end()) return;
    Put(Host(base, call.value), it->second[2]);
    Put(Host(base, call.value + 4), it->second[3]);
    Put(Host(base, call.value + kValueType), it->second[1]);
    call(g_write, stat);
    ++taken;
  });
  REXLOG_INFO("[online] server stats: {} in the file, {} given to the game", rows.size(), taken);
  if (taken == asked) NoteStats(std::move(data));
}

void InstallStats() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_read = dispatcher->GetFunction(kReadStat);
  g_write = dispatcher->GetFunction(kWriteStat);
}

}  // namespace gtav::online

REX_HOOK_RAW(sub_82FCEE78) {
  if (!gtav::online::Active()) return __imp__sub_82FCEE78(ctx, base);
  const uint32_t stats = ctx.r3.u32;
  if (!*Host(base, stats + kSendAsked)) return;
  PutByte(base, stats + kSendFailed, !gtav::online::SaveServerStats(ctx, base));
  PutByte(base, stats + kSendAsked, 0);
  PutByte(base, stats + kSendState, *Host(base, stats + kSendState) & ~kSendWaits);
}
