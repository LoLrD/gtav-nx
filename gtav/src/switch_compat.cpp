#include <fcntl.h>
#include <pthread.h>
#include <switch.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include <rex/cvar.h>
#include <rex/logging.h>

#include "switch_compat.h"

REXCVAR_DEFINE_INT32(gtav_switch_present_interval, 0, "GTAV",
                     "Vblanks each presented frame stays on screen on Switch (0 = the window's default)");
REXCVAR_DEFINE_UINT32(gtav_switch_handheld_config, 0x92220007, "GTAV",
                      "Horizon performance configuration requested for handheld mode at start (0x92220007 = GPU "
                      "460.8 MHz with memory 1600 MHz; 0 = keep the system's)");
REXCVAR_DEFINE_STRING(gtav_io_bench_file, "", "GTAV",
                      "Diagnostic (Switch): 10 s after start, time 64 KB reads of this SD file (sdmc:/...) through "
                      "pread and through fsFileRead, alternating, and log both");

extern "C" int __real_pthread_detach(pthread_t thread);
extern "C" void RexSwitchPerfIntervalSwap(unsigned vblanks);

extern "C" int __wrap_pthread_detach(pthread_t thread) {
  __real_pthread_detach(thread);
  return 0;
}

namespace gtav::switch_compat {

void ApplyPresentInterval() {
  RexSwitchPerfIntervalSwap(unsigned(std::max(0, REXCVAR_GET(gtav_switch_present_interval))));
}

void ApplyHandheldConfiguration() {
  const uint32_t config = REXCVAR_GET(gtav_switch_handheld_config);
  if (!config) {
    return;
  }
  if (Result rc = apmInitialize(); R_FAILED(rc)) {
    REXLOG_WARN("apm: service unavailable (0x{:X}), handheld clocks left to the system", rc);
    return;
  }
  uint32_t before = 0;
  apmGetPerformanceConfiguration(ApmPerformanceMode_Normal, &before);
  const Result rc = apmSetPerformanceConfiguration(ApmPerformanceMode_Normal, config);
  REXLOG_INFO("apm: handheld configuration 0x{:08X} -> 0x{:08X} (result 0x{:X})", before, config, rc);
}

namespace {

constexpr uint32_t kChunk = 64 * 1024;

void IoBench(std::string path) {
  std::this_thread::sleep_for(std::chrono::seconds(10));
  const int fd = open(path.c_str(), O_RDONLY);
  FsFileSystem* sd = fsdevGetDeviceFileSystem("sdmc");
  FsFile file{};
  const std::string inner = path.substr(path.find(':') + 1);
  const Result rc = sd ? fsFsOpenFile(sd, inner.c_str(), FsOpenMode_Read, &file) : MAKERESULT(Module_Libnx, LibnxError_NotFound);
  if (fd < 0 || R_FAILED(rc)) {
    REXLOG_WARN("[io-bench] cannot open {} (fd {}, rc {:X})", path, fd, rc);
    if (fd >= 0) close(fd);
    return;
  }
  s64 size = 0;
  fsFileGetSize(&file, &size);
  std::vector<uint8_t> buffer(kChunk);
  uint64_t seed = 0x9E3779B97F4A7C15ull;
  auto next = [&seed] {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return seed;
  };
  auto read = [&](int method, s64 offset) {
    const auto start = std::chrono::steady_clock::now();
    if (method == 0) {
      pread(fd, buffer.data(), kChunk, offset);
    } else {
      u64 got = 0;
      fsFileRead(&file, offset, buffer.data(), kChunk, FsReadOption_None, &got);
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
  };
  double ms[2][2] = {};
  int count[2][2] = {};
  const s64 blocks = (size - kChunk) / 4096;
  for (int i = 0; i < 400; i++) {
    const int method = i & 1;
    ms[method][0] += read(method, s64(next() % uint64_t(blocks)) * 4096);
    count[method][0]++;
  }
  for (int method = 0; method < 2; method++) {
    s64 offset = s64(next() % uint64_t(blocks)) * 4096;
    for (int i = 0; i < 100 && offset + kChunk <= size; i++, offset += kChunk) {
      ms[method][1] += read(method, offset);
      count[method][1]++;
    }
  }
  fsFileClose(&file);
  close(fd);
  const char* names[2] = {"pread", "fsFileRead"};
  for (int method = 0; method < 2; method++)
    REXLOG_INFO("[io-bench] {} 64 KB: random {} reads {:.2f} ms each ({:.1f} MB/s), sequential {} reads {:.2f} ms each "
                "({:.1f} MB/s)",
                names[method], count[method][0], ms[method][0] / count[method][0],
                count[method][0] * 64.0 / 1024.0 / (ms[method][0] / 1000.0), count[method][1],
                ms[method][1] / count[method][1], count[method][1] * 64.0 / 1024.0 / (ms[method][1] / 1000.0));
}

}  // namespace

void StartIoBench() {
  const std::string path = REXCVAR_GET(gtav_io_bench_file);
  if (!path.empty()) std::thread(IoBench, path).detach();
}

}  // namespace gtav::switch_compat
