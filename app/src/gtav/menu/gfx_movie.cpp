#include "gfx_movie.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <string>
#include <string_view>

namespace gtav::menu {

namespace {

constexpr uint16_t kEnd = 0;
constexpr uint16_t kPlaceObject2 = 26;
constexpr uint16_t kSprite = 39;
constexpr uint16_t kText = 11;
constexpr uint16_t kExport = 56;
constexpr uint16_t kImport = 57;
constexpr uint16_t kImport2 = 71;
constexpr std::array<uint16_t, 4> kShapes = {2, 22, 32, 83};
constexpr std::array<uint16_t, 22> kDefinitions = {2,  6,  7,  10, 11, 14, 20, 21, 22, 32,   33,
                                                   34, 35, 36, 37, 39, 46, 48, 60, 75, 83, 1009};
constexpr uint32_t kGlyphL = 'L' - 32;
constexpr uint32_t kGlyphR = 'R' - 32;
constexpr uint32_t kGlyphZ = 'Z' - 32;
constexpr uint32_t kGlyphB = 'B' - 32;

uint16_t Le16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
uint32_t Le32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

void PutLe16(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v));
  out.push_back(uint8_t(v >> 8));
}

void PutLe32(std::vector<uint8_t>& out, uint32_t v) {
  PutLe16(out, v & 0xFFFF);
  PutLe16(out, v >> 16);
}

class BitReader {
 public:
  BitReader(std::span<const uint8_t> data, size_t byte) : data_(data), bit_(byte * 8) {}

  bool Get(int bits, uint32_t* value) {
    if (bit_ + size_t(bits) > data_.size() * 8) return false;
    uint32_t v = 0;
    for (int i = 0; i < bits; ++i, ++bit_) v = v << 1 | ((data_[bit_ >> 3] >> (7 - (bit_ & 7))) & 1);
    *value = v;
    return true;
  }

  bool Signed(int bits, int32_t* value) {
    uint32_t v = 0;
    if (!Get(bits, &v)) return false;
    *value = bits && (v >> (bits - 1)) ? int32_t(int64_t(v) - (int64_t(1) << bits)) : int32_t(v);
    return true;
  }

  void Align() { bit_ = (bit_ + 7) & ~size_t(7); }
  size_t Byte() const { return bit_ >> 3; }
  size_t Bit() const { return bit_; }

 private:
  std::span<const uint8_t> data_;
  size_t bit_;
};

class BitWriter {
 public:
  void Put(uint32_t value, int bits) {
    for (int i = bits - 1; i >= 0; --i) {
      if (used_ == 8) out_.push_back(0), used_ = 0;
      out_.back() |= uint8_t(((value >> i) & 1) << (7 - used_));
      ++used_;
    }
  }
  void Signed(int32_t value, int bits) { Put(uint32_t(value) & ((bits < 32 ? (1u << bits) : 0u) - 1u), bits); }
  void Align() { used_ = 8; }
  std::vector<uint8_t>& Bytes() { return out_; }

 private:
  std::vector<uint8_t> out_;
  int used_ = 8;
};

int SignedBits(int32_t v) {
  int bits = 1;
  while (v < -(int64_t(1) << (bits - 1)) || v >= (int64_t(1) << (bits - 1))) ++bits;
  return bits;
}

int UnsignedBits(uint32_t v) {
  int bits = 1;
  while (v >> bits) ++bits;
  return bits;
}

struct Tag {
  uint16_t code;
  std::vector<uint8_t> data;
  bool long_form;
};

struct Movie {
  std::vector<uint8_t> header;
  std::vector<Tag> tags;
};

struct Rect {
  int32_t x0, x1, y0, y1;
};

bool ReadRect(BitReader& r, Rect* rect) {
  uint32_t bits = 0;
  if (!r.Get(5, &bits)) return false;
  const bool ok = r.Signed(int(bits), &rect->x0) && r.Signed(int(bits), &rect->x1) && r.Signed(int(bits), &rect->y0) &&
                  r.Signed(int(bits), &rect->y1);
  r.Align();
  return ok;
}

bool SkipMatrix(BitReader& r, bool* identity) {
  uint32_t flag = 0, bits = 0;
  int32_t a = 0, b = 0;
  *identity = true;
  for (int part = 0; part < 2; ++part) {
    if (!r.Get(1, &flag)) return false;
    if (!flag) continue;
    if (!r.Get(5, &bits) || !r.Signed(int(bits), &a) || !r.Signed(int(bits), &b)) return false;
    if (part == 0 ? (a != 0x10000 || b != 0x10000) : (a != 0 || b != 0)) *identity = false;
  }
  if (!r.Get(5, &bits) || !r.Signed(int(bits), &a) || !r.Signed(int(bits), &b)) return false;
  if (a || b) *identity = false;
  r.Align();
  return true;
}

std::optional<std::vector<Tag>> ParseTags(std::span<const uint8_t> data, size_t at) {
  std::vector<Tag> tags;
  while (at + 2 <= data.size()) {
    const uint16_t head = Le16(data.data() + at);
    at += 2;
    uint32_t size = head & 0x3F;
    const bool long_form = size == 0x3F;
    if (long_form) {
      if (at + 4 > data.size()) return {};
      size = Le32(data.data() + at);
      at += 4;
    }
    if (size > data.size() - at) return {};
    tags.push_back({uint16_t(head >> 6), std::vector<uint8_t>(data.begin() + at, data.begin() + at + size), long_form});
    at += size;
    if (tags.back().code == kEnd) return at == data.size() ? std::optional(tags) : std::nullopt;
  }
  return {};
}

void PutTags(std::vector<uint8_t>& out, const std::vector<Tag>& tags) {
  for (const Tag& tag : tags) {
    if (tag.long_form || tag.data.size() >= 0x3F) {
      PutLe16(out, uint32_t(tag.code) << 6 | 0x3F);
      PutLe32(out, uint32_t(tag.data.size()));
    } else {
      PutLe16(out, uint32_t(tag.code) << 6 | uint32_t(tag.data.size()));
    }
    out.insert(out.end(), tag.data.begin(), tag.data.end());
  }
}

std::optional<Movie> ParseMovie(std::span<const uint8_t> gfx) {
  if (gfx.size() < 8 || std::memcmp(gfx.data(), "GFX", 3) != 0 || Le32(gfx.data() + 4) != gfx.size()) return {};
  BitReader r(gfx, 8);
  Rect frame;
  if (!ReadRect(r, &frame) || r.Byte() + 4 > gfx.size()) return {};
  const size_t start = r.Byte() + 4;
  std::optional<std::vector<Tag>> tags = ParseTags(gfx, start);
  if (!tags) return {};
  return Movie{std::vector<uint8_t>(gfx.begin(), gfx.begin() + start), std::move(*tags)};
}

std::vector<uint8_t> WriteMovie(const Movie& movie) {
  std::vector<uint8_t> out = movie.header;
  PutTags(out, movie.tags);
  const uint32_t size = uint32_t(out.size());
  for (int i = 0; i < 4; ++i) out[4 + i] = uint8_t(size >> (8 * i));
  return out;
}

bool IsShape(uint16_t code) { return std::find(kShapes.begin(), kShapes.end(), code) != kShapes.end(); }

struct Placement {
  size_t character_at;
  uint16_t depth;
  uint16_t character;
  bool identity;
};

std::optional<std::vector<Placement>> Placements(const Tag& sprite) {
  std::vector<Placement> result;
  size_t at = 4;
  while (at + 2 <= sprite.data.size()) {
    const uint16_t head = Le16(sprite.data.data() + at);
    at += 2;
    uint32_t size = head & 0x3F;
    if (size == 0x3F) {
      if (at + 4 > sprite.data.size()) return {};
      size = Le32(sprite.data.data() + at);
      at += 4;
    }
    if (size > sprite.data.size() - at) return {};
    const uint16_t code = head >> 6;
    if (code == kEnd) return result;
    if (code == 70) return {};
    if (code == kPlaceObject2 && size >= 5 && (sprite.data[at] & 0x02)) {
      bool identity = true;
      if (sprite.data[at] & 0x04) {
        BitReader r(std::span<const uint8_t>(sprite.data.data() + at, size), 5);
        if (!SkipMatrix(r, &identity)) return {};
      }
      result.push_back({at + 3, Le16(sprite.data.data() + at + 1), Le16(sprite.data.data() + at + 3), identity});
    }
    at += size;
  }
  return {};
}

struct TextRecord {
  uint8_t flags;
  uint16_t font;
  std::vector<uint8_t> color;
  int16_t x, y;
  uint16_t height;
  std::vector<std::pair<uint32_t, int32_t>> glyphs;
};

struct Text {
  std::vector<uint8_t> prefix;
  uint32_t glyph_bits, advance_bits;
  std::vector<TextRecord> records;
};

std::optional<Text> ParseText(const Tag& tag) {
  BitReader r(tag.data, 2);
  Rect bounds;
  bool identity = true;
  if (!ReadRect(r, &bounds) || !SkipMatrix(r, &identity)) return {};
  size_t at = r.Byte();
  if (at + 2 > tag.data.size()) return {};
  Text text{std::vector<uint8_t>(tag.data.begin(), tag.data.begin() + at), tag.data[at], tag.data[at + 1], {}};
  at += 2;
  const size_t color_size = tag.code == kText ? 3 : 4;
  while (true) {
    if (at >= tag.data.size()) return {};
    TextRecord record{tag.data[at++], 0, {}, 0, 0, 0, {}};
    if (!record.flags) return text;
    if (!(record.flags & 0x80)) return {};
    const size_t need = (record.flags & 0x08 ? 4 : 0) + (record.flags & 0x04 ? color_size : 0) +
                        (record.flags & 0x01 ? 2 : 0) + (record.flags & 0x02 ? 2 : 0) + 1;
    if (at + need > tag.data.size()) return {};
    if (record.flags & 0x08) record.font = Le16(tag.data.data() + at), at += 2;
    if (record.flags & 0x04) {
      record.color.assign(tag.data.begin() + at, tag.data.begin() + at + color_size);
      at += color_size;
    }
    if (record.flags & 0x01) record.x = int16_t(Le16(tag.data.data() + at)), at += 2;
    if (record.flags & 0x02) record.y = int16_t(Le16(tag.data.data() + at)), at += 2;
    if (record.flags & 0x08) record.height = Le16(tag.data.data() + at), at += 2;
    const uint32_t count = tag.data[at++];
    BitReader glyphs(tag.data, at);
    for (uint32_t i = 0; i < count; ++i) {
      uint32_t index = 0;
      int32_t advance = 0;
      if (!glyphs.Get(int(text.glyph_bits), &index) || !glyphs.Signed(int(text.advance_bits), &advance)) return {};
      record.glyphs.emplace_back(index, advance);
    }
    glyphs.Align();
    at = glyphs.Byte();
    text.records.push_back(std::move(record));
  }
}

std::vector<uint8_t> WriteText(const Text& text) {
  uint32_t glyph_bits = text.glyph_bits, advance_bits = text.advance_bits;
  for (const TextRecord& record : text.records)
    for (const auto& [index, advance] : record.glyphs) {
      glyph_bits = std::max<uint32_t>(glyph_bits, uint32_t(UnsignedBits(index)));
      advance_bits = std::max<uint32_t>(advance_bits, uint32_t(SignedBits(advance)));
    }
  std::vector<uint8_t> out = text.prefix;
  out.push_back(uint8_t(glyph_bits));
  out.push_back(uint8_t(advance_bits));
  for (const TextRecord& record : text.records) {
    out.push_back(record.flags);
    if (record.flags & 0x08) PutLe16(out, record.font);
    if (record.flags & 0x04) out.insert(out.end(), record.color.begin(), record.color.end());
    if (record.flags & 0x01) PutLe16(out, uint16_t(record.x));
    if (record.flags & 0x02) PutLe16(out, uint16_t(record.y));
    if (record.flags & 0x08) PutLe16(out, record.height);
    out.push_back(uint8_t(record.glyphs.size()));
    BitWriter w;
    for (const auto& [index, advance] : record.glyphs) {
      w.Put(index, int(glyph_bits));
      w.Signed(advance, int(advance_bits));
    }
    out.insert(out.end(), w.Bytes().begin(), w.Bytes().end());
  }
  out.push_back(0);
  return out;
}

bool SkipBytes(BitReader& r, size_t count) {
  uint32_t skipped = 0;
  for (size_t i = 0; i < count; ++i)
    if (!r.Get(8, &skipped)) return false;
  return true;
}

bool ReadCount(BitReader& r, bool extended, uint32_t* count) {
  if (!r.Get(8, count)) return false;
  if (*count != 0xFF || !extended) return true;
  uint32_t low = 0, high = 0;
  if (!r.Get(8, &low) || !r.Get(8, &high)) return false;
  *count = low | high << 8;
  return true;
}

bool ReadStyles(BitReader& r, int version, std::vector<size_t>* colors) {
  r.Align();
  const size_t color_size = version >= 3 ? 4 : 3;
  uint32_t count = 0;
  if (!ReadCount(r, version >= 2, &count)) return false;
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t type = 0;
    bool identity = true;
    if (!r.Get(8, &type)) return false;
    if (type == 0x00) {
      colors->push_back(r.Byte());
      if (!SkipBytes(r, color_size)) return false;
    } else if (type == 0x10 || type == 0x12 || type == 0x13) {
      uint32_t head = 0;
      if (!SkipMatrix(r, &identity) || !r.Get(8, &head) || !SkipBytes(r, (head & 0x0F) * (1 + color_size)) ||
          (type == 0x13 && !SkipBytes(r, 2)))
        return false;
    } else if (type >= 0x40 && type <= 0x43) {
      if (!SkipBytes(r, 2) || !SkipMatrix(r, &identity)) return false;
    } else {
      return false;
    }
  }
  uint32_t lines = 0;
  return ReadCount(r, true, &lines) && SkipBytes(r, lines * (2 + color_size));
}

struct ShapeScan {
  std::vector<size_t> colors;
  size_t last_path_bit = 0;
  uint32_t fill_bits = 0;
  uint32_t last_fill0 = 0, last_fill1 = 0;
  bool last_path_new_styles = false;
  int last_path_edges = 0;
  Rect last_box{};
};

std::optional<ShapeScan> ScanShape(const Tag& shape) {
  const int version = shape.code == 2 ? 1 : shape.code == 22 ? 2 : shape.code == 32 ? 3 : 0;
  if (!version) return {};
  BitReader r(shape.data, 2);
  Rect bounds;
  ShapeScan scan;
  uint32_t fill_bits = 0, line_bits = 0;
  if (!ReadRect(r, &bounds) || !ReadStyles(r, version, &scan.colors) || !r.Get(4, &fill_bits) ||
      !r.Get(4, &line_bits))
    return {};
  bool any_path = false;
  int32_t x = 0, y = 0;
  auto extend = [&scan, &x, &y] {
    scan.last_box = {std::min(scan.last_box.x0, x), std::max(scan.last_box.x1, x), std::min(scan.last_box.y0, y),
                     std::max(scan.last_box.y1, y)};
  };
  while (true) {
    const size_t start = r.Bit();
    uint32_t edge = 0;
    if (!r.Get(1, &edge)) return {};
    if (!edge) {
      uint32_t flags = 0, fill0 = 0, fill1 = 0, line = 0;
      if (!r.Get(5, &flags)) return {};
      if (!flags) break;
      const uint32_t record_fill_bits = fill_bits;
      if (flags & 1) {
        uint32_t bits = 0;
        if (!r.Get(5, &bits) || !r.Signed(int(bits), &x) || !r.Signed(int(bits), &y)) return {};
      }
      if (((flags & 2) && !r.Get(int(fill_bits), &fill0)) || ((flags & 4) && !r.Get(int(fill_bits), &fill1)) ||
          ((flags & 8) && !r.Get(int(line_bits), &line)))
        return {};
      if ((flags & 16) &&
          (!ReadStyles(r, version, &scan.colors) || !r.Get(4, &fill_bits) || !r.Get(4, &line_bits)))
        return {};
      if (flags & 1) {
        scan.last_path_bit = start;
        scan.fill_bits = record_fill_bits;
        scan.last_fill0 = fill0;
        scan.last_fill1 = fill1;
        scan.last_path_new_styles = flags & 16;
        scan.last_path_edges = 0;
        scan.last_box = {x, x, y, y};
        any_path = true;
      }
      continue;
    }
    uint32_t straight = 0, bits_field = 0;
    if (!r.Get(1, &straight) || !r.Get(4, &bits_field)) return {};
    const int bits = int(bits_field) + 2;
    int32_t dx = 0, dy = 0;
    if (straight) {
      uint32_t general = 0, vertical = 0;
      if (!r.Get(1, &general)) return {};
      if (general) {
        if (!r.Signed(bits, &dx) || !r.Signed(bits, &dy)) return {};
      } else if (!r.Get(1, &vertical) || !r.Signed(bits, vertical ? &dy : &dx)) {
        return {};
      }
      x += dx, y += dy;
    } else {
      int32_t cx = 0, cy = 0;
      if (!r.Signed(bits, &cx) || !r.Signed(bits, &cy) || !r.Signed(bits, &dx) || !r.Signed(bits, &dy)) return {};
      x += cx + dx, y += cy + dy;
    }
    extend();
    ++scan.last_path_edges;
  }
  if (!any_path) return {};
  return scan;
}

std::optional<std::vector<uint8_t>> WhitenFace(const Tag& shape, uint16_t id) {
  const std::optional<ShapeScan> scan = ScanShape(shape);
  if (!scan) return {};
  std::vector<uint8_t> data = shape.data;
  size_t whitened = 0;
  for (size_t at : scan->colors) {
    if (!data[at] && !data[at + 1] && !data[at + 2]) continue;
    data[at] = data[at + 1] = data[at + 2] = 255;
    ++whitened;
  }
  if (!whitened) return {};
  data[0] = uint8_t(id), data[1] = uint8_t(id >> 8);
  return data;
}

std::optional<std::vector<uint8_t>> ReplaceArrow(const Tag& shape, uint16_t id, bool plus) {
  const std::optional<ShapeScan> scan = ScanShape(shape);
  if (!scan || scan->last_path_new_styles || scan->last_path_edges < 3 || scan->last_path_edges > 8) return {};
  const uint32_t fill = scan->last_fill0 ? scan->last_fill0 : scan->last_fill1;
  if (!fill) return {};
  Rect bounds;
  BitReader header(shape.data, 2);
  if (!ReadRect(header, &bounds)) return {};
  const int32_t side = std::max(scan->last_box.x1 - scan->last_box.x0, scan->last_box.y1 - scan->last_box.y0);
  const int32_t cx = (bounds.x0 + bounds.x1) / 2, cy = (bounds.y0 + bounds.y1) / 2;
  const int32_t arm = side / 2, half = std::max(1, side * 14 / 100);
  std::vector<std::pair<int32_t, int32_t>> points = {
      {cx - arm, cy - half}, {cx + arm, cy - half}, {cx + arm, cy + half}, {cx - arm, cy + half}};
  if (plus)
    points = {{cx - half, cy - arm}, {cx + half, cy - arm}, {cx + half, cy - half}, {cx + arm, cy - half},
              {cx + arm, cy + half}, {cx + half, cy + half}, {cx + half, cy + arm}, {cx - half, cy + arm},
              {cx - half, cy + half}, {cx - arm, cy + half}, {cx - arm, cy - half}, {cx - half, cy - half}};
  BitReader copy(shape.data, 0);
  BitWriter w;
  for (size_t i = 0; i < scan->last_path_bit; ++i) {
    uint32_t bit = 0;
    copy.Get(1, &bit);
    w.Put(bit, 1);
  }
  const int move_bits = std::max(SignedBits(points[0].first), SignedBits(points[0].second));
  w.Put(0, 1);
  w.Put(0b00111, 5);
  w.Put(uint32_t(move_bits), 5);
  w.Signed(points[0].first, move_bits);
  w.Signed(points[0].second, move_bits);
  w.Put(0, int(scan->fill_bits));
  w.Put(fill, int(scan->fill_bits));
  for (size_t i = 1; i <= points.size(); ++i) {
    const int32_t dx = points[i % points.size()].first - points[i - 1].first;
    const int32_t dy = points[i % points.size()].second - points[i - 1].second;
    const int bits = std::max({2, SignedBits(dx), SignedBits(dy)});
    w.Put(0b11, 2);
    w.Put(uint32_t(bits - 2), 4);
    w.Put(1, 1);
    w.Signed(dx, bits);
    w.Signed(dy, bits);
  }
  w.Put(0, 6);
  std::vector<uint8_t> data = std::move(w.Bytes());
  data[0] = uint8_t(id), data[1] = uint8_t(id >> 8);
  return data;
}

class Restyler {
 public:
  explicit Restyler(Movie& movie) : movie_(movie) {
    for (size_t i = 0; i < movie_.tags.size(); ++i) {
      const Tag& tag = movie_.tags[i];
      if (tag.code == kExport) {
        ReadNames(tag, 0, &exports_);
        for (const auto& [name, id] : exports_) next_id_ = std::max<uint32_t>(next_id_, id + 1u);
      }
      if (tag.code == kImport || tag.code == kImport2) {
        const auto url_end = std::find(tag.data.begin(), tag.data.end(), uint8_t(0));
        const size_t skip = size_t(url_end - tag.data.begin()) + 1 + (tag.code == kImport2 ? 2 : 0);
        std::map<std::string, uint16_t> imported;
        ReadNames(tag, skip, &imported);
        for (const auto& [name, id] : imported) next_id_ = std::max<uint32_t>(next_id_, id + 1u);
      }
      if (std::find(kDefinitions.begin(), kDefinitions.end(), tag.code) != kDefinitions.end() && tag.data.size() >= 2) {
        index_[Le16(tag.data.data())] = i;
        next_id_ = std::max<uint32_t>(next_id_, Le16(tag.data.data()) + 1u);
      }
    }
  }

  bool Run(bool swap_face_buttons) {
    for (int button : {30, 31, 32, 33, 38, 39})
      if (!ReplaceShape(button)) return false;
    if (!RenameShoulders()) return false;
    if (swap_face_buttons && !SwapFaceSprites()) return false;
    if (next_id_ > 0xFFFF) return false;
    movie_.tags.insert(movie_.tags.begin() + std::ptrdiff_t(first_sprite_), added_.begin(), added_.end());
    return true;
  }

 private:
  static void ReadNames(const Tag& tag, size_t at, std::map<std::string, uint16_t>* names) {
    if (at + 2 > tag.data.size()) return;
    uint32_t count = Le16(tag.data.data() + at);
    at += 2;
    while (count-- && at + 2 < tag.data.size()) {
      const uint16_t id = Le16(tag.data.data() + at);
      at += 2;
      const auto end = std::find(tag.data.begin() + std::ptrdiff_t(at), tag.data.end(), uint8_t(0));
      if (end == tag.data.end()) return;
      (*names)[std::string(tag.data.begin() + std::ptrdiff_t(at), end)] = id;
      at = size_t(end - tag.data.begin()) + 1;
    }
  }

  Tag* Character(uint16_t id) {
    const auto it = index_.find(id);
    return it == index_.end() ? nullptr : &movie_.tags[it->second];
  }

  Tag* Button(int number, size_t* index) {
    const auto it = exports_.find("button_" + std::to_string(number));
    if (it == exports_.end()) return nullptr;
    Tag* tag = Character(it->second);
    if (!tag || tag->code != kSprite) return nullptr;
    *index = index_[it->second];
    return tag;
  }

  Tag* InnerShape(const Tag& child) {
    if (child.code != kSprite) return nullptr;
    const std::optional<std::vector<Placement>> inner = Placements(child);
    if (!inner || inner->size() != 1 || !(*inner)[0].identity) return nullptr;
    Tag* shape = Character((*inner)[0].character);
    return shape && IsShape(shape->code) ? shape : nullptr;
  }

  bool ReplaceShape(int number) {
    size_t sprite_index = 0;
    Tag* sprite = Button(number, &sprite_index);
    if (!sprite) return false;
    const std::optional<std::vector<Placement>> placed = Placements(*sprite);
    if (!placed) return false;
    const bool face = number <= 33;
    const Placement* target = nullptr;
    const Tag* shape = nullptr;
    for (const Placement& p : *placed) {
      Tag* child = Character(p.character);
      if (!child) continue;
      Tag* candidate = face ? (IsShape(child->code) ? child : nullptr) : InnerShape(*child);
      if (!candidate) continue;
      if (target) return false;
      target = &p;
      shape = candidate;
    }
    if (!target) return false;
    const uint16_t id = uint16_t(next_id_++);
    std::optional<std::vector<uint8_t>> restyled = face ? WhitenFace(*shape, id) : ReplaceArrow(*shape, id, number == 38);
    if (!restyled) return false;
    added_.push_back({shape->code, std::move(*restyled), true});
    sprite->data[target->character_at] = uint8_t(id);
    sprite->data[target->character_at + 1] = uint8_t(id >> 8);
    first_sprite_ = std::min(first_sprite_, sprite_index);
    return true;
  }

  bool RenameShoulders() {
    struct Shoulder {
      Tag* tag;
      Text text;
    };
    std::array<Shoulder, 4> shoulders{};
    std::map<uint32_t, int32_t> advance;
    for (int i = 0; i < 4; ++i) {
      size_t index = 0;
      Tag* sprite = Button(34 + i, &index);
      if (!sprite) return false;
      const std::optional<std::vector<Placement>> placed = Placements(*sprite);
      if (!placed) return false;
      for (const Placement& p : *placed) {
        Tag* child = Character(p.character);
        if (!child || child->code != kText) continue;
        if (shoulders[size_t(i)].tag) return false;
        std::optional<Text> text = ParseText(*child);
        if (!text || text->records.size() != 1 || text->records[0].glyphs.size() != 2) return false;
        for (const auto& [glyph, width] : text->records[0].glyphs) advance[glyph] = width;
        shoulders[size_t(i)] = {child, std::move(*text)};
      }
      if (!shoulders[size_t(i)].tag) return false;
    }
    if (!advance.count(kGlyphL) || !advance.count(kGlyphR) || !advance.count(kGlyphB)) return false;
    advance[kGlyphZ] = advance[kGlyphB];
    const std::array<std::vector<uint32_t>, 4> labels = {
        {{kGlyphL}, {kGlyphZ, kGlyphL}, {kGlyphR}, {kGlyphZ, kGlyphR}}};
    for (size_t i = 0; i < 4; ++i) {
      TextRecord& record = shoulders[i].text.records[0];
      int32_t width = 0;
      for (const auto& [glyph, w] : record.glyphs) width += w;
      const double center = record.x + width / 2.0;
      record.glyphs.clear();
      int32_t fresh = 0;
      for (uint32_t glyph : labels[i]) {
        record.glyphs.emplace_back(glyph, advance[glyph]);
        fresh += advance[glyph];
      }
      record.x = int16_t(std::lround(center - fresh / 2.0));
      if (record.x) record.flags |= 0x01;
      shoulders[i].tag->data = WriteText(shoulders[i].text);
      shoulders[i].tag->long_form = true;
    }
    return true;
  }

  bool SwapFaceSprites() {
    constexpr std::array<std::pair<int, int>, 2> kPairs = {{{30, 31}, {32, 33}}};
    for (const auto& [first_num, second_num] : kPairs) {
      size_t idx_a = 0, idx_b = 0;
      Tag* a = Button(first_num, &idx_a);
      Tag* b = Button(second_num, &idx_b);
      if (!a || !b || a == b || a->data.size() < 2 || b->data.size() < 2) return false;
      std::swap(a->data, b->data);
      std::swap(a->data[0], b->data[0]);
      std::swap(a->data[1], b->data[1]);
      std::swap(a->long_form, b->long_form);
    }
    return true;
  }

  Movie& movie_;
  std::map<std::string, uint16_t> exports_;
  std::map<uint16_t, size_t> index_;
  std::vector<Tag> added_;
  uint32_t next_id_ = 1;
  size_t first_sprite_ = SIZE_MAX;
};

}  // namespace

std::optional<std::vector<uint8_t>> SwitchButtonsMovie(std::span<const uint8_t> gfx, bool swap_face_buttons) {
  std::optional<Movie> movie = ParseMovie(gfx);
  if (!movie) return {};
  Restyler restyler(*movie);
  if (!restyler.Run(swap_face_buttons)) return {};
  return WriteMovie(*movie);
}

}  // namespace gtav::menu
