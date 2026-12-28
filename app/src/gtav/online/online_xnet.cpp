#include "online_peer.h"

#include <rex/hook.h>
#include <rex/memory/utils.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xam/online_play.h>
#include <rex/system/xmemory.h>
#include <rex/system/xsocket.h>

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#define GTAV_ONLINE_IMPORT(name) \
  extern "C" REX_FUNC(name);     \
  static rex::ppc::detail::PPCFuncRegistrar _ppc_reg_##name(#name, &name);

#define GTAV_ONLINE_SOCKET_CALL(name)  \
  extern "C" REX_FUNC(local##name);    \
  GTAV_ONLINE_IMPORT(name)             \
  extern "C" REX_FUNC(name) {          \
    ctx.r4.u64 = ToSdk(ctx.r4.u32);    \
    local##name(ctx, base);            \
  }

GTAV_ONLINE_IMPORT(__imp__NetDll_XNetGetTitleXnAddr)
GTAV_ONLINE_IMPORT(__imp__NetDll_XNetXnAddrToInAddr)
GTAV_ONLINE_IMPORT(__imp__NetDll_XNetInAddrToXnAddr)
GTAV_ONLINE_IMPORT(__imp__NetDll_XNetConnect)
GTAV_ONLINE_IMPORT(__imp__NetDll_XNetGetConnectStatus)
GTAV_ONLINE_IMPORT(__imp__NetDll_XNetUnregisterInAddr)
GTAV_ONLINE_IMPORT(__imp__NetDll_XNetRegisterKey)
GTAV_ONLINE_IMPORT(__imp__NetDll_bind)
GTAV_ONLINE_IMPORT(__imp__NetDll_closesocket)
GTAV_ONLINE_IMPORT(__imp__NetDll_select)
GTAV_ONLINE_IMPORT(__imp__NetDll_socket)
GTAV_ONLINE_IMPORT(__imp__NetDll_accept)
GTAV_ONLINE_IMPORT(__imp__NetDll_sendto)

extern "C" REX_FUNC(local__imp__NetDll_XNetGetTitleXnAddr);
extern "C" REX_FUNC(local__imp__NetDll_XNetXnAddrToInAddr);
extern "C" REX_FUNC(local__imp__NetDll_XNetInAddrToXnAddr);
extern "C" REX_FUNC(local__imp__NetDll_XNetRegisterKey);
extern "C" REX_FUNC(local__imp__NetDll_bind);
extern "C" REX_FUNC(local__imp__NetDll_closesocket);
extern "C" REX_FUNC(local__imp__NetDll_select);
extern "C" REX_FUNC(local__imp__NetDll_socket);
extern "C" REX_FUNC(local__imp__NetDll_accept);
extern "C" REX_FUNC(local__imp__NetDll_sendto);

namespace {

using namespace gtav::online;
using Clock = std::chrono::steady_clock;
using rex::memory::load_and_swap;
using rex::memory::store_and_swap;
using rex::system::XSocket;

constexpr uint32_t kFionread = 0x4004667F;
constexpr uint32_t kConnectWaiting = 1, kConnected = 2, kConnectLost = 3;
constexpr uint32_t kMostSockets = 64;
constexpr uint32_t kSdkHandle = 0x80000000, kNoSocket = 0xFFFFFFFF;

std::mutex g_key_mutex;
std::array<uint8_t, 8> g_key{};

bool Online() { return rex::system::xam::OnlinePlay(); }

bool HasAddress() { return rex::system::xam::NetworkSeen(); }

std::string Ip(uint32_t ip) {
  return fmt::format("{}.{}.{}.{}", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
}

uint8_t* At(uint32_t guest) { return rex::system::kernel_memory()->TranslateVirtual(guest); }

uint32_t ToSdk(uint32_t socket) { return socket == kNoSocket ? socket : socket | kSdkHandle; }

uint32_t ToGame(uint32_t handle) { return handle == kNoSocket ? handle : handle & ~kSdkHandle; }

auto Socket(uint32_t handle) { return rex::system::kernel_state()->object_table()->LookupObject<XSocket>(handle); }

bool HasData(uint32_t handle) {
  const auto socket = Socket(handle);
  if (!socket) return true;
  uint8_t waiting[4] = {};
  socket->IOControl(kFionread, waiting);
  return load_and_swap<uint32_t>(waiting) != 0;
}

bool TakesDatagrams(uint32_t handle) {
  const auto socket = Socket(handle);
  return socket && socket->bound_port();
}

std::vector<uint32_t> Handles(uint32_t set) {
  std::vector<uint32_t> handles;
  if (!set) return handles;
  const uint32_t count = std::min(load_and_swap<uint32_t>(At(set)), kMostSockets);
  for (uint32_t i = 0; i < count; ++i) handles.push_back(ToSdk(load_and_swap<uint32_t>(At(set + 4 + 4 * i))));
  return handles;
}

void Store(uint32_t set, const std::vector<uint32_t>& handles) {
  if (!set) return;
  store_and_swap<uint32_t>(At(set), uint32_t(handles.size()));
  for (uint32_t i = 0; i < handles.size(); ++i) store_and_swap<uint32_t>(At(set + 4 + 4 * i), ToGame(handles[i]));
}

void HandToSdk(uint32_t set) {
  if (!set) return;
  const std::vector<uint32_t> handles = Handles(set);
  for (uint32_t i = 0; i < handles.size(); ++i) store_and_swap<uint32_t>(At(set + 4 + 4 * i), handles[i]);
}

void HandToGame(uint32_t set) { Store(set, Handles(set)); }

Clock::time_point Deadline(uint32_t timeout) {
  if (!timeout) return Clock::time_point::max();
  return Clock::now() + std::chrono::seconds(load_and_swap<int32_t>(At(timeout))) +
         std::chrono::microseconds(load_and_swap<int32_t>(At(timeout + 4)));
}

}  // namespace

extern "C" REX_FUNC(__imp__NetDll_XNetGetTitleXnAddr) {
  const uint32_t address = ctx.r4.u32;
  local__imp__NetDll_XNetGetTitleXnAddr(ctx, base);
  if (HasAddress()) std::memcpy(At(address), Me().xnaddr.data(), kXnaddrBytes);
}

extern "C" REX_FUNC(__imp__NetDll_XNetXnAddrToInAddr) {
  if (!HasAddress()) return local__imp__NetDll_XNetXnAddrToInAddr(ctx, base);
  std::memcpy(At(ctx.r6.u32), At(ctx.r4.u32), 4);
  NoteNet("the address of a console: " + Ip(load_and_swap<uint32_t>(At(ctx.r6.u32))));
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetInAddrToXnAddr) {
  if (!HasAddress()) return local__imp__NetDll_XNetInAddrToXnAddr(ctx, base);
  const uint32_t ip = ctx.r4.u32;
  const auto player = PlayerAt(ip);
  const Xnaddr* found = ip == Me().ip ? &Me().xnaddr : player ? &player->xnaddr : nullptr;
  NoteNet("the console at " + Ip(ip) + (found ? "" : ": unknown"));
  if (!found) {
    ctx.r3.u64 = 1;
    return;
  }
  if (ctx.r5.u32) std::memcpy(At(ctx.r5.u32), found->data(), kXnaddrBytes);
  if (ctx.r6.u32) {
    std::lock_guard lock(g_key_mutex);
    std::memcpy(At(ctx.r6.u32), g_key.data(), g_key.size());
  }
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetConnect) {
  (void)base;
  NoteNet("connect to " + Ip(ctx.r4.u32));
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetGetConnectStatus) {
  (void)base;
  const uint32_t ip = ctx.r4.u32;
  if (ip == Me().ip) {
    ctx.r3.u64 = kConnected;
    return;
  }
  switch (PeerReach(ip)) {
    case Reach::kHeard: ctx.r3.u64 = kConnected; break;
    case Reach::kWaiting: ctx.r3.u64 = kConnectWaiting; break;
    case Reach::kLost: ctx.r3.u64 = kConnectLost; break;
  }
  NoteNet(fmt::format("the link to {}: {}", Ip(ip), ctx.r3.u32));
}

extern "C" REX_FUNC(__imp__NetDll_XNetUnregisterInAddr) {
  (void)base;
  ctx.r3.u64 = 0;
}

extern "C" REX_FUNC(__imp__NetDll_XNetRegisterKey) {
  if (ctx.r4.u32) {
    std::lock_guard lock(g_key_mutex);
    std::memcpy(g_key.data(), At(ctx.r4.u32), g_key.size());
  }
  local__imp__NetDll_XNetRegisterKey(ctx, base);
  NoteNet(fmt::format("a session key registered: {}", ctx.r3.u32));
}

extern "C" REX_FUNC(__imp__NetDll_bind) {
  const uint32_t handle = ToSdk(ctx.r4.u32), name = ctx.r5.u32;
  ctx.r4.u64 = handle;
  local__imp__NetDll_bind(ctx, base);
  const uint16_t port = load_and_swap<uint16_t>(At(name + 2));
  NoteNet(fmt::format("socket bound to port {}: {}", port, ctx.r3.u32));
  if (ctx.r3.u32 == 0) SocketBound(port, handle);
}

extern "C" REX_FUNC(__imp__NetDll_closesocket) {
  const uint32_t handle = ToSdk(ctx.r4.u32);
  ctx.r4.u64 = handle;
  local__imp__NetDll_closesocket(ctx, base);
  SocketClosed(handle);
}

extern "C" REX_FUNC(__imp__NetDll_select) {
  const uint32_t reads = ctx.r5.u32, writes = ctx.r6.u32, errors = ctx.r7.u32;
  if (!Online()) {
    for (const uint32_t set : {reads, writes, errors}) HandToSdk(set);
    local__imp__NetDll_select(ctx, base);
    for (const uint32_t set : {reads, writes, errors}) HandToGame(set);
    return;
  }
  const Clock::time_point deadline = Deadline(ctx.r8.u32);
  const std::vector<uint32_t> wanted = Handles(reads);
  std::vector<uint32_t> writable = Handles(writes);
  std::erase_if(writable, [](uint32_t handle) { return !TakesDatagrams(handle); });
  for (;;) {
    const uint64_t seen = Arrivals();
    std::vector<uint32_t> ready;
    std::copy_if(wanted.begin(), wanted.end(), std::back_inserter(ready), HasData);
    if (!ready.empty() || !writable.empty() || Clock::now() >= deadline) {
      Store(reads, ready);
      Store(writes, writable);
      Store(errors, {});
      ctx.r3.u64 = ready.size() + writable.size();
      return;
    }
    WaitArrival(seen, std::min(deadline, Clock::now() + std::chrono::milliseconds(50)));
  }
}

extern "C" REX_FUNC(__imp__NetDll_socket) {
  local__imp__NetDll_socket(ctx, base);
  ctx.r3.u64 = ToGame(ctx.r3.u32);
}

extern "C" REX_FUNC(__imp__NetDll_accept) {
  ctx.r4.u64 = ToSdk(ctx.r4.u32);
  local__imp__NetDll_accept(ctx, base);
  ctx.r3.u64 = ToGame(ctx.r3.u32);
}

GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_connect)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_getsockname)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_ioctlsocket)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_listen)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_recv)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_recvfrom)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_send)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_setsockopt)
GTAV_ONLINE_SOCKET_CALL(__imp__NetDll_shutdown)

extern "C" REX_FUNC(__imp__NetDll_sendto) {
  const uint32_t to = ctx.r8.u32;
  ctx.r4.u64 = ToSdk(ctx.r4.u32);
  if (Online() && to) {
    const auto socket = Socket(ctx.r4.u32);
    const uint32_t ip = load_and_swap<uint32_t>(At(to + 4));
    const uint16_t port = load_and_swap<uint16_t>(At(to + 2));
    const bool sent = socket && SendGame(ip, socket->bound_port(), port, At(ctx.r5.u32), ctx.r6.u32);
    NoteNet(fmt::format("send from port {} to {}:{}{}", socket ? socket->bound_port() : 0, Ip(ip), port,
                        sent ? "" : ", not the other copy"));
    if (sent) {
      ctx.r3.u64 = ctx.r6.u32;
      return;
    }
  }
  local__imp__NetDll_sendto(ctx, base);
}
