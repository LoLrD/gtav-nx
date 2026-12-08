#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace rex::filesystem {

class Entry;

using ReadFilter = void (*)(Entry& entry, uint64_t offset, std::span<uint8_t> data);
using ReadExtension = size_t (*)(Entry& entry, uint64_t offset, std::span<uint8_t> buffer, size_t bytes_read);
using SizeExtension = uint64_t (*)(Entry& entry);

void SetReadFilter(ReadFilter filter);
ReadFilter GetReadFilter();
void SetReadExtension(ReadExtension extension);
ReadExtension GetReadExtension();
void SetSizeExtension(SizeExtension extension);
uint64_t ReportedSize(Entry& entry);

}  // namespace rex::filesystem
