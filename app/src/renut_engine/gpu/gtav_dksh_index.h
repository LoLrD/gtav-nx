#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

namespace banjo::renut_gpu {

class DkshIndex {
 public:
  using Place = std::pair<long, uint32_t>;
  struct Record {
    uint64_t key;
    uint64_t at_size;
  };
  static_assert(sizeof(Record) == 16);

  class Found {
   public:
    Found() = default;
    Found(uint64_t key, Place place) : value_(key, place), found_(true) {}
    const std::pair<uint64_t, Place> *operator->() const { return &value_; }
    bool operator==(const Found &other) const { return found_ == other.found_ && value_.first == other.value_.first; }

   private:
    std::pair<uint64_t, Place> value_{};
    bool found_ = false;
  };

  class Slot {
   public:
    Slot(DkshIndex &index, uint64_t key) : index_(index), key_(key) {}
    void operator=(const Place &place) { index_.Set(key_, place); }

   private:
    DkshIndex &index_;
    uint64_t key_;
  };

  Found find(uint64_t key) const {
    if (const Record *r = Packed(key))
      return {key, PlaceOf(*r)};
    const auto it = fresh_.find(key);
    return it == fresh_.end() ? Found() : Found(key, it->second);
  }
  Found end() const { return {}; }
  size_t count(uint64_t key) const { return Packed(key) || fresh_.count(key); }
  size_t size() const { return packed_.size() - dropped_ + fresh_.size(); }
  bool empty() const { return size() == 0; }
  Slot operator[](uint64_t key) { return {*this, key}; }
  void erase(const Found &found) { erase(found->first); }
  void erase(uint64_t key) {
    if (Record *r = Packed(key)) {
      r->at_size = 0;
      ++dropped_;
    } else {
      fresh_.erase(key);
    }
  }

  void Take(std::vector<Record> records) {
    packed_ = std::move(records);
    fresh_.clear();
    dropped_ = 0;
    Sort();
  }
  void Pack() {
    if (fresh_.empty())
      return;
    std::vector<Record> all = Records();
    packed_ = {};
    Take(std::move(all));
  }
  std::vector<Record> Records() const {
    std::vector<Record> all;
    all.reserve(size());
    for (const Record &r : packed_)
      if (r.at_size)
        all.push_back(r);
    for (const auto &[key, place] : fresh_)
      all.push_back({key, Packing(place)});
    return all;
  }
  size_t Bytes() const { return packed_.capacity() * sizeof(Record); }

 private:
  static constexpr uint64_t kAtMask = 0xFFFFFFFFFFull;

  static uint64_t Packing(const Place &place) { return uint64_t(place.first) | uint64_t(place.second) << 40; }
  static Place PlaceOf(const Record &r) { return {long(r.at_size & kAtMask), uint32_t(r.at_size >> 40)}; }

  const Record *Packed(uint64_t key) const {
    const auto it = std::lower_bound(packed_.begin(), packed_.end(), key, [](const Record &r, uint64_t k) { return r.key < k; });
    return it != packed_.end() && it->key == key && it->at_size ? &*it : nullptr;
  }
  Record *Packed(uint64_t key) { return const_cast<Record *>(std::as_const(*this).Packed(key)); }

  void Set(uint64_t key, const Place &place) {
    if (Record *r = Packed(key))
      r->at_size = Packing(place);
    else
      fresh_[key] = place;
  }

  void Sort() {
    std::sort(packed_.begin(), packed_.end(), [](const Record &a, const Record &b) {
      return a.key != b.key ? a.key < b.key : (a.at_size & kAtMask) > (b.at_size & kAtMask);
    });
    packed_.erase(std::unique(packed_.begin(), packed_.end(), [](const Record &a, const Record &b) { return a.key == b.key; }), packed_.end());
  }

  std::vector<Record> packed_;
  std::unordered_map<uint64_t, Place> fresh_;
  size_t dropped_ = 0;
};

}  // namespace banjo::renut_gpu
