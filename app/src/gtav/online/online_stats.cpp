#include "online_stats.h"

#include "../gtav_guest.h"

#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <array>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <unordered_map>
#include <vector>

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

using Row = std::array<uint32_t, 4>;

PPCFunc* g_read = nullptr;
PPCFunc* g_write = nullptr;
std::vector<Row> g_on_disk;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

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
    fn(ctx, base);
    return ctx.r3.u32 & 0xFF;
  }
};

}  // namespace

namespace gtav::online {

void SaveServerStats(PPCContext& ctx, uint8_t* base) {
  std::vector<Row> rows;
  {
    Call call{ctx, base};
    ForEachServerStat(base, [&](uint32_t name, uint32_t stat) {
      if (!call(g_read, stat)) return;
      rows.push_back({name, Word(base, call.value + kValueType), Word(base, call.value), Word(base, call.value + 4)});
    });
  }
  if (rows == g_on_disk) return;
  const std::filesystem::path path = File(), fresh = path.string() + ".new";
  std::filesystem::create_directories(path.parent_path());
  {
    std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(rows.data()), std::streamsize(rows.size() * sizeof(Row)));
    if (!file.flush()) {
      REXLOG_ERROR("[online] {}: cannot write {} stats", path.string(), rows.size());
      return;
    }
  }
  std::filesystem::rename(fresh, path);
  REXLOG_INFO("[online] server stats: wrote {}", rows.size());
  g_on_disk = std::move(rows);
}

void LoadServerStats(PPCContext& ctx, uint8_t* base) {
  std::unordered_map<uint32_t, Row> rows;
  std::ifstream file(File(), std::ios::binary);
  for (Row row; file.read(reinterpret_cast<char*>(row.data()), sizeof(Row));) rows.emplace(row[0], row);
  uint32_t taken = 0;
  Call call{ctx, base};
  ForEachServerStat(base, [&](uint32_t name, uint32_t stat) {
    const auto it = rows.find(name);
    if (it == rows.end()) return;
    Put(Host(base, call.value), it->second[2]);
    Put(Host(base, call.value + 4), it->second[3]);
    Put(Host(base, call.value + kValueType), it->second[1]);
    call(g_write, stat);
    ++taken;
  });
  REXLOG_INFO("[online] server stats: {} in the file, {} given to the game", rows.size(), taken);
}

void InstallStats() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_read = dispatcher->GetFunction(kReadStat);
  g_write = dispatcher->GetFunction(kWriteStat);
}

}  // namespace gtav::online
