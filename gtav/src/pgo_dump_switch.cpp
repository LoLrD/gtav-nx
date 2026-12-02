#include <rex/filesystem.h>
#include <rex/logging.h>

#include <sys/stat.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" void __gcov_dump(void);
extern "C" void __gcov_reset(void);
extern "C" [[noreturn]] void __real___libnx_exit(int rc);

namespace {

constexpr int kPeriodSeconds = 300;
constexpr int kStartDelaySeconds = 30;

std::once_flag g_prepared;
std::mutex g_dump_mutex;
int g_dumps = 0;

const std::string& Dir() {
  static const std::string dir = (rex::filesystem::GetExecutableFolder() / "pgo").string();
  return dir;
}

void Prepare() {
  if (mkdir(Dir().c_str(), 0777) != 0 && errno != EEXIST) {
    REXLOG_ERROR("[pgo] cannot create {}: {}", Dir(), std::strerror(errno));
  }
  setenv("GCOV_PREFIX", Dir().c_str(), 1);
  setenv("GCOV_PREFIX_STRIP", "1", 1);
  REXLOG_INFO("[pgo] instrumented build: profile goes to {} every {} s, on {}/dump.flag and on exit", Dir(),
              kPeriodSeconds, Dir());
}

bool WriteEntry(FILE* out, const std::filesystem::path& path) {
  FILE* in = std::fopen(path.c_str(), "rb");
  if (!in) return false;
  std::vector<uint8_t> data(std::filesystem::file_size(path));
  const bool read = std::fread(data.data(), 1, data.size(), in) == data.size();
  std::fclose(in);
  const std::string name = path.filename().string();
  const uint32_t name_size = uint32_t(name.size());
  const uint32_t data_size = uint32_t(data.size());
  return read && std::fwrite(&name_size, sizeof(name_size), 1, out) == 1 &&
         std::fwrite(name.data(), 1, name.size(), out) == name.size() &&
         std::fwrite(&data_size, sizeof(data_size), 1, out) == 1 &&
         std::fwrite(data.data(), 1, data.size(), out) == data.size();
}

void Pack() {
  const std::filesystem::path pack = std::filesystem::path(Dir()) / "pgo.pack";
  const std::filesystem::path part = std::filesystem::path(Dir()) / "pgo.pack.part";
  FILE* out = std::fopen(part.c_str(), "wb");
  if (!out) {
    REXLOG_ERROR("[pgo] cannot create {}: {}", part.string(), std::strerror(errno));
    return;
  }
  size_t files = 0;
  bool ok = true;
  for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(Dir())) {
    if (entry.path().extension() != ".gcda") continue;
    ok = WriteEntry(out, entry.path());
    if (!ok) break;
    ++files;
  }
  ok = std::fclose(out) == 0 && ok;
  std::remove(pack.c_str());
  if (!ok || std::rename(part.c_str(), pack.c_str()) != 0) {
    REXLOG_ERROR("[pgo] {} not written after {} files: {}", pack.string(), files, std::strerror(errno));
    return;
  }
  REXLOG_INFO("[pgo] {} profile files packed into {}", files, pack.string());
}

void Dump(const char* reason, bool pack) {
  std::call_once(g_prepared, Prepare);
  std::lock_guard lock(g_dump_mutex);
  const auto start = std::chrono::steady_clock::now();
  __gcov_dump();
  __gcov_reset();
  if (pack) Pack();
  const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
  REXLOG_INFO("[pgo] profile #{} written to {} ({}, {:.1f} s)", ++g_dumps, Dir(), reason, took.count());
  rex::FlushLogging();
}

void Run() {
  std::this_thread::sleep_for(std::chrono::seconds(kStartDelaySeconds));
  std::call_once(g_prepared, Prepare);
  const std::string flag = Dir() + "/dump.flag";
  bool answered = false;
  int idle = 0;
  for (;;) {
    std::this_thread::sleep_for(std::chrono::seconds(1));
    struct stat st;
    if (stat(flag.c_str(), &st) == 0) {
      if (!answered) {
        Dump("requested", true);
        answered = true;
        idle = 0;
      }
      if (std::remove(flag.c_str()) == 0) {
        answered = false;
      }
      continue;
    }
    if (++idle >= kPeriodSeconds) {
      Dump("periodic", false);
      idle = 0;
    }
  }
}

const bool g_started = [] {
  std::thread(Run).detach();
  return true;
}();

}  // namespace

extern "C" [[noreturn]] void __wrap___libnx_exit(int rc) {
  Dump("exit", true);
  __real___libnx_exit(rc);
}
