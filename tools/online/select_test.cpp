#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/memory/utils.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/system/xsocket.h>

#include <pthread.h>
#include <time.h>

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <optional>
#include <thread>
#include <vector>

REXCVAR_DECLARE(bool, net_offline_sockets);

extern "C" REX_FUNC(local__imp__NetDll_socket);
extern "C" REX_FUNC(local__imp__NetDll_closesocket);
extern "C" REX_FUNC(local__imp__NetDll_select);

namespace {

using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;
using Milliseconds = std::chrono::duration<double, std::milli>;
using rex::memory::load_and_swap;
using rex::memory::store_and_swap;
using rex::system::XSocket;

constexpr uint32_t kSetBytes = 4 + 64 * 4;
constexpr uint32_t kDatagram = 2, kStream = 1, kNonBlocking = 0x8004667E;

int g_failed = 0;

void Check(bool good, const char* what) {
  std::printf("%s %s\n", good ? "ok  " : "FAIL", what);
  g_failed += !good;
}

uint8_t* Base() { return rex::system::kernel_memory()->virtual_membase(); }
uint8_t* At(uint32_t guest) { return rex::system::kernel_memory()->TranslateVirtual(guest); }

uint32_t Alloc(uint32_t size) { return rex::system::kernel_memory()->SystemHeapAlloc(size); }

uint32_t Open(uint32_t type) {
  PPCContext ctx{};
  ctx.r4.u64 = 2;
  ctx.r5.u64 = type;
  local__imp__NetDll_socket(ctx, Base());
  return ctx.r3.u32;
}

void Close(uint32_t handle) {
  PPCContext ctx{};
  ctx.r4.u64 = handle;
  local__imp__NetDll_closesocket(ctx, Base());
}

void Arrive(uint32_t handle) {
  const uint8_t data[] = {1, 2, 3};
  rex::system::kernel_state()->object_table()->LookupObject<XSocket>(handle)->QueuePacket(0x7F000001, 1, data, sizeof(data));
}

struct Set {
  uint32_t guest = 0;
  explicit Set(const std::vector<uint32_t>& handles) : guest(Alloc(kSetBytes)) {
    store_and_swap<uint32_t>(At(guest), uint32_t(handles.size()));
    for (size_t i = 0; i < handles.size(); ++i) store_and_swap<uint32_t>(At(guest + 4 + 4 * uint32_t(i)), handles[i]);
  }
  std::vector<uint32_t> Left() const {
    std::vector<uint32_t> handles(load_and_swap<uint32_t>(At(guest)));
    for (size_t i = 0; i < handles.size(); ++i) handles[i] = load_and_swap<uint32_t>(At(guest + 4 + 4 * uint32_t(i)));
    return handles;
  }
};

struct Result {
  int32_t ready;
  double ms, cpu_ms;
};

double ThreadCpuMs() { return double(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID)) / 1e6; }

Result Select(const Set* reads, const Set* writes, const Set* errors, std::optional<std::chrono::milliseconds> timeout) {
  PPCContext ctx{};
  ctx.r4.u64 = 1;
  ctx.r5.u64 = reads ? reads->guest : 0;
  ctx.r6.u64 = writes ? writes->guest : 0;
  ctx.r7.u64 = errors ? errors->guest : 0;
  if (timeout) {
    const uint32_t at = Alloc(8);
    store_and_swap<int32_t>(At(at), int32_t(timeout->count() / 1000));
    store_and_swap<int32_t>(At(at + 4), int32_t(timeout->count() % 1000 * 1000));
    ctx.r8.u64 = at;
  }
  const auto started = Clock::now();
  const double cpu = ThreadCpuMs();
  local__imp__NetDll_select(ctx, Base());
  return {ctx.r3.s32, Milliseconds(Clock::now() - started).count(), ThreadCpuMs() - cpu};
}

void RunSelect() {
  using Handles = std::vector<uint32_t>;
  const uint32_t a = Open(kDatagram), b = Open(kDatagram), stream = Open(kStream);

  Set quiet({a, b});
  Result r = Select(&quiet, nullptr, nullptr, 300ms);
  Check(r.ready == 0 && quiet.Left().empty(), "nothing arrived: no socket is ready");
  Check(r.ms >= 299 && r.ms < 400, "nothing arrived: it waits as long as the game asked");
  Check(r.cpu_ms < 5, "the wait does not load the core");

  Set now({a});
  r = Select(&now, nullptr, nullptr, 0ms);
  Check(r.ready == 0 && r.ms < 50, "zero time: it answers at once");

  Arrive(b);
  Set one({a, b});
  r = Select(&one, nullptr, nullptr, 1000ms);
  Check(r.ready == 1 && one.Left() == Handles{b} && r.ms < 50, "a waiting packet: only its socket stays, at once");

  std::jthread([&] { std::this_thread::sleep_for(100ms); Arrive(a); }).detach();
  Set later({a});
  r = Select(&later, nullptr, nullptr, 2000ms);
  Check(r.ready == 1 && later.Left() == Handles{a} && r.ms > 80 && r.ms < 300, "a packet that comes later ends the wait");

  const uint32_t c = Open(kDatagram);
  std::jthread([&] { std::this_thread::sleep_for(100ms); Arrive(c); }).detach();
  Set endless({c});
  r = Select(&endless, nullptr, nullptr, std::nullopt);
  Check(r.ready == 1 && r.ms > 80 && r.ms < 300, "no time given: it waits for the packet");

  const uint32_t d = Open(kDatagram);
  std::jthread([&] { std::this_thread::sleep_for(100ms); Arrive(c); }).detach();
  Set other({d});
  r = Select(&other, nullptr, nullptr, 300ms);
  Check(r.ready == 0 && r.ms >= 299 && r.ms < 400, "a packet for another socket does not end the wait");

  std::jthread([&] { std::this_thread::sleep_for(100ms); Close(d); }).detach();
  Set closing({d});
  r = Select(&closing, nullptr, nullptr, std::nullopt);
  Check(r.ms > 80 && r.ms < 300, "closing the socket ends the wait");

  Set writes({a, stream}), errors({a, stream});
  r = Select(nullptr, &writes, &errors, 1000ms);
  Check(r.ready == 1 && writes.Left() == Handles{a} && errors.Left().empty() && r.ms < 50,
        "a packet can be sent at once, a connection never opens, no socket has an error");
}

void RunOtherCalls() {
  auto* objects = rex::system::kernel_state()->object_table();
  const auto from = objects->LookupObject<XSocket>(Open(kDatagram)), to = objects->LookupObject<XSocket>(Open(kDatagram));
  rex::system::N_XSOCKADDR_IN name{}, sender{};
  name.sin_family = 2;
  name.sin_port = 1000;
  rex::system::N_XSOCKADDR peer{};
  int peer_size = sizeof(peer);
  uint32_t sender_size = 0;
  uint8_t yes[4], data[8] = {5, 6, 7}, got[8] = {};
  store_and_swap<uint32_t>(yes, 1);

  Check(to->Bind(&name, sizeof(name)) == 0 && to->bound_port() == 1000, "bind and getsockname");
  Check(to->IOControl(kNonBlocking, yes) == 0, "ioctlsocket");
  Check(to->SetOption(0xFFFF, 0x0020, yes, sizeof(yes)) == 0, "setsockopt");
  Check(to->Listen(1) == 0, "listen");
  Check(!to->Accept(&peer, &peer_size), "accept: nobody connects");
  Check(to->Connect(&peer, sizeof(peer)) != 0, "connect: nobody to connect to");
  Check(to->Recv(got, sizeof(got), 0) == -1, "recv: nothing arrived");
  Check(from->SendTo(data, 3, 0, &name, sizeof(name)) == 3, "sendto");
  Check(to->RecvFrom(got, sizeof(got), 0, &sender, &sender_size) == 3 && got[2] == 7, "recvfrom: the packet that was sent");
  Check(from->Send(data, 3, 0) == 3, "send");
  Check(to->Shutdown(2) == 0, "shutdown");
  Check(to->Close() == 0 && to->Close() == 0, "closesocket, twice too");
}

}  // namespace

int main(int, char** argv) {
  rex::Runtime runtime(argv[1]);
  if (runtime.Setup({.tool_mode = true}) != 0) return 2;
  REXCVAR_SET(net_offline_sockets, true);
  RunSelect();
  RunOtherCalls();
  std::printf("%s\n", g_failed ? "FAILED" : "all good");
  std::fflush(stdout);
  std::_Exit(g_failed != 0);
}
