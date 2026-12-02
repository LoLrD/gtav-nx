#include <rex/filesystem/read_filter.h>

#include <rex/filesystem/entry.h>

#include <atomic>

namespace rex::filesystem {

namespace {

std::atomic<ReadFilter> g_read_filter{nullptr};
std::atomic<ReadExtension> g_read_extension{nullptr};
std::atomic<SizeExtension> g_size_extension{nullptr};

}  // namespace

void SetReadFilter(ReadFilter filter) { g_read_filter.store(filter, std::memory_order_release); }

ReadFilter GetReadFilter() { return g_read_filter.load(std::memory_order_acquire); }

void SetReadExtension(ReadExtension extension) { g_read_extension.store(extension, std::memory_order_release); }

ReadExtension GetReadExtension() { return g_read_extension.load(std::memory_order_acquire); }

void SetSizeExtension(SizeExtension extension) { g_size_extension.store(extension, std::memory_order_release); }

uint64_t ReportedSize(Entry& entry) {
  const SizeExtension extension = g_size_extension.load(std::memory_order_acquire);
  return entry.size() + (extension ? extension(entry) : 0);
}

}  // namespace rex::filesystem
