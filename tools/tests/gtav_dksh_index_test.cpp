#include "renut_engine/gpu/gtav_dksh_index.h"

#include <chrono>
#include <cstdio>
#include <random>

using banjo::renut_gpu::DkshIndex;

namespace {

int g_failures = 0;

void Check(bool ok, const char *what) {
  if (!ok) {
    ++g_failures;
    std::printf("FAIL: %s\n", what);
  }
}

using Map = std::unordered_map<uint64_t, DkshIndex::Place>;

bool Same(const DkshIndex &index, const Map &map) {
  if (index.size() != map.size()) return false;
  for (const auto &[key, place] : map) {
    const auto found = index.find(key);
    if (found == index.end() || found->second != place || !index.count(key)) return false;
  }
  return index.Records().size() == map.size();
}

double Nanoseconds(std::chrono::steady_clock::time_point from, size_t times) {
  return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - from).count() / double(times);
}

}  // namespace

int main() {
  constexpr size_t kRecords = 435721;
  std::mt19937_64 random(7);
  Map map;
  std::vector<DkshIndex::Record> records;
  long at = 262144;
  for (size_t i = 0; i < kRecords; ++i) {
    const uint64_t key = i % 1000 == 999 ? records[i - 500].key : random();
    const uint32_t size = 64 + uint32_t(random() % 20000);
    records.push_back({key, uint64_t(at) | uint64_t(size) << 40});
    map[key] = {at, size};
    at += 12 + long(size);
  }
  DkshIndex index;
  Check(index.empty() && index.find(5) == index.end() && !index.count(5), "nothing in an empty index");
  auto from = std::chrono::steady_clock::now();
  index.Take(records);
  std::printf("%zu records packed in %.0f ms, %zu bytes\n", index.size(), Nanoseconds(from, 1) / 1e6, index.Bytes());
  Check(Same(index, map), "the later record of a key is the one kept");

  std::vector<uint64_t> keys;
  for (const auto &[key, _] : map) keys.push_back(key);
  std::shuffle(keys.begin(), keys.end(), random);
  size_t hits = 0;
  from = std::chrono::steady_clock::now();
  for (const uint64_t key : keys) hits += index.count(key);
  const double packed = Nanoseconds(from, keys.size());
  from = std::chrono::steady_clock::now();
  for (const uint64_t key : keys) hits += map.count(key);
  std::printf("a lookup: %.0f ns packed, %.0f ns in the map\n", packed, Nanoseconds(from, keys.size()));
  Check(hits == 2 * keys.size(), "every key found");

  for (int step = 0; step < 20000; ++step) {
    const uint64_t key = random() % 3 ? keys[random() % keys.size()] : random();
    if (random() % 2) {
      const DkshIndex::Place place{long(random() % (1ull << 39)), uint32_t(random() % (1u << 24))};
      index[key] = {place.first, place.second};
      map[key] = place;
    } else if (const auto found = index.find(key); found == index.end()) {
      Check(!map.count(key), "a key not found is in neither");
    } else {
      index.erase(found);
      map.erase(key);
    }
  }
  Check(Same(index, map), "stores and drops as the map's");
  index.Pack();
  Check(Same(index, map), "the same after the new records are packed");
  index.Pack();
  Check(Same(index, map), "packing twice changes nothing");
  std::printf("gtav_dksh_index_test: %s\n", g_failures ? "FAILED" : "ok");
  return g_failures != 0;
}
