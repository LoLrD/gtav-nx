#include "renut_engine/gpu/backend/captures_archive.h"

#include <rex/filesystem.h>
#include <rex/logging.h>

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace renut::gpu::captures {
namespace {

constexpr size_t kBlock = 512;
constexpr size_t kMostQueued = 32u << 20;
constexpr uint64_t kMostArchive = 3ull << 30;

struct Entry {
  std::string name;
  std::vector<uint8_t> data;
};

struct Archive {
  std::mutex mutex;
  std::condition_variable changed;
  std::deque<Entry> queue;
  size_t queued = 0;
  bool finish = false;
  std::thread thread;
  std::ofstream file;
  std::string stamp;
  uint64_t written = 0;
  uint32_t entries = 0, parts = 0;
};

Archive &Shared() {
  static Archive *archive = new Archive;
  return *archive;
}

std::array<char, kBlock> Header(const std::string &name, uint64_t size) {
  constexpr size_t kNameSize = 100, kMode = 100, kOwner = 108, kGroup = 116, kSize = 124, kTime = 136, kSum = 148,
                   kType = 156, kMagic = 257;
  std::array<char, kBlock> h{};
  std::memcpy(h.data(), name.data(), std::min(name.size(), kNameSize - 1));
  std::snprintf(h.data() + kMode, 8, "%07o", 0644u);
  std::snprintf(h.data() + kOwner, 8, "%07o", 0u);
  std::snprintf(h.data() + kGroup, 8, "%07o", 0u);
  std::snprintf(h.data() + kSize, 12, "%011llo", static_cast<unsigned long long>(size));
  std::snprintf(h.data() + kTime, 12, "%011llo", static_cast<unsigned long long>(std::time(nullptr)));
  h[kType] = '0';
  std::memcpy(h.data() + kMagic, "ustar\00000", 8);
  std::memset(h.data() + kSum, ' ', 8);
  unsigned sum = 0;
  for (const char c : h) sum += static_cast<unsigned char>(c);
  std::snprintf(h.data() + kSum, 8, "%06o", sum);
  return h;
}

std::string Stamp() {
  const std::time_t now = std::time(nullptr);
  char text[32] = {};
  std::strftime(text, sizeof(text), "%Y%m%d_%H%M%S", std::localtime(&now));
  return text;
}

void Open(Archive &a) {
  if (a.stamp.empty()) a.stamp = Stamp();
  ++a.parts;
  const std::filesystem::path folder = rex::filesystem::GetExecutableFolder() / "capturas";
  std::error_code error;
  std::filesystem::create_directories(folder, error);
  const std::string part = a.parts > 1 ? "_" + std::to_string(a.parts) : std::string();
  const std::filesystem::path path = folder / ("captures_" + a.stamp + part + ".tar");
  a.file.clear();
  a.file.open(path, std::ios::binary | std::ios::trunc);
  a.written = 0;
  a.entries = 0;
  REXLOG_INFO("[captures] this run's pictures go to {}", path.string());
}

void Close(Archive &a) {
  if (!a.file.is_open()) return;
  const std::array<char, kBlock * 2> end{};
  a.file.write(end.data(), std::streamsize(end.size()));
  a.file.close();
  REXLOG_INFO("[captures] {} files, {} bytes{}", a.entries, a.written, a.file ? "" : ": the end was not written");
}

void Write(Archive &a, const Entry &entry) {
  const size_t padding = (kBlock - entry.data.size() % kBlock) % kBlock;
  const uint64_t size = kBlock + entry.data.size() + padding;
  if (a.file.is_open() && a.written + size > kMostArchive) Close(a);
  if (!a.file.is_open()) Open(a);
  const std::array<char, kBlock> header = Header(entry.name, entry.data.size());
  const std::array<char, kBlock> zeros{};
  a.file.write(header.data(), std::streamsize(header.size()));
  a.file.write(reinterpret_cast<const char *>(entry.data.data()), std::streamsize(entry.data.size()));
  a.file.write(zeros.data(), std::streamsize(padding));
  a.file.flush();
  if (!a.file) {
    REXLOG_WARN("[captures] {} was not written: is the card full?", entry.name);
    a.file.close();
    return;
  }
  a.written += size;
  ++a.entries;
}

void Run() {
  Archive &a = Shared();
  std::unique_lock lock(a.mutex);
  for (;;) {
    a.changed.wait(lock, [&] { return a.finish || !a.queue.empty(); });
    if (a.queue.empty()) break;
    const Entry &entry = a.queue.front();
    lock.unlock();
    Write(a, entry);
    lock.lock();
    a.queued -= entry.data.size();
    a.queue.pop_front();
    a.changed.notify_all();
  }
  Close(a);
}

}  // namespace

void Put(std::string name, std::vector<uint8_t> data) {
  Archive &a = Shared();
  {
    std::lock_guard lock(a.mutex);
    a.queued += data.size();
    a.queue.push_back({std::move(name), std::move(data)});
    if (!a.thread.joinable()) a.thread = std::thread(Run);
  }
  a.changed.notify_all();
}

void Put(std::string name, const std::string &text) { Put(std::move(name), std::vector<uint8_t>(text.begin(), text.end())); }

void WaitForRoom() {
  Archive &a = Shared();
  std::unique_lock lock(a.mutex);
  a.changed.wait(lock, [&] { return a.queued < kMostQueued; });
}

bool Writing() {
  Archive &a = Shared();
  std::lock_guard lock(a.mutex);
  return !a.queue.empty();
}

void Finish() {
  Archive &a = Shared();
  std::thread thread;
  {
    std::lock_guard lock(a.mutex);
    if (!a.thread.joinable()) return;
    a.finish = true;
    thread = std::move(a.thread);
  }
  a.changed.notify_all();
  thread.join();
  std::lock_guard lock(a.mutex);
  a.finish = false;
}

}  // namespace renut::gpu::captures
