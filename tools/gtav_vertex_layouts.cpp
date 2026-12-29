#define main ShaderDumpMain
#include "gtav_shader_dump.cpp"
#undef main

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <set>

namespace {

using Bytes = std::vector<uint8_t>;

constexpr uint32_t kCreateD3DDeclaration = 0x838126B8, kCreateDeclaration = 0x832C5BF0, kTypes = 0x83993F48, kUsages = 0x83993F88;
constexpr uint32_t kFormatsToDeclaration = 0x832B5AB0, kFormatClear = 0x832B6350, kFormatCopy = 0x832BB7A0;
constexpr uint32_t kFormatPosition = 0x832BB8B8, kFormatNormal = 0x832BB9A8, kFormatColor = 0x832BBA48, kFormatColor1 = 0x832BBAD0;
constexpr uint32_t kFormatTexture = 0x832BBB58, kFormatTangent = 0x832BBC18;
constexpr uint32_t kElementWords = 7, kMostElements = 16;
constexpr uint32_t kReturn = 0x4E800020, kSaveLink = 0x7D8802A6;
constexpr uint32_t kLastTexture = 13, kTexture = 5;
constexpr uint8_t kChannel[16] = {0, 6, 7, 2, 8, 8, 5, 5, 5, 5, 5, 5, 5, 5, 4, 3};
constexpr uint8_t kFormatSize[16] = {2, 4, 6, 8, 4, 8, 12, 16, 4, 4, 4, 0, 0, 0, 4, 8};

struct Element {
  uint32_t stream, channel, index, format;
};
using Layout = std::vector<Element>;

Bytes g_image;
std::map<std::string, bool> g_layouts;
bool g_from_code = true;
std::map<uint32_t, std::string> g_effects;
std::map<uint32_t, long> g_materials;
constexpr long kMetByChance = 2;
long g_models, g_unread;

uint32_t ImageWord(uint32_t at) { return Be32(g_image.data() + (at - kImageBase)); }

void Add(const Layout& layout) {
  std::string line;
  std::map<uint32_t, uint32_t> offset;
  for (const Element& e : layout) {
    if (e.format >= 16 || !kFormatSize[e.format] || e.channel > 8) throw std::runtime_error("an element of no known format");
    char text[64];
    snprintf(text, sizeof text, "%s%u:%u:%08X:%u:%u", line.empty() ? "" : " ", e.stream, offset[e.stream],
             ImageWord(kTypes + 4 * e.format), g_image[kUsages + e.channel - kImageBase], e.index);
    line += text;
    offset[e.stream] += kFormatSize[e.format];
  }
  g_layouts[line] |= g_from_code;
}

uint32_t PairOf(uint32_t format) { return format == 1 ? 3 : format == 14 ? 15 : format == 5 ? 7 : 0; }

struct Format {
  uint32_t mask = 0;
  uint64_t types = 0;
  bool wide = false;

  uint32_t Of(uint32_t c) const { return c < 16 && mask >> c & 1 ? uint32_t(types >> (4 * c)) & 15 : 16; }
  void Set(uint32_t c, bool on, uint32_t type) {
    mask = (mask & ~(1u << c)) | uint32_t(on) << c;
    types = (types & ~(15ull << (4 * c))) | uint64_t(type & 15) << (4 * c);
  }
};

uint32_t AddFormat(const Format& format, uint32_t stream, uint32_t (&count)[9], Layout& layout) {
  static constexpr uint8_t kWideOrder[16] = {0, 3, 4, 5, 14, 15, 6, 7, 8, 9, 10, 11, 12, 13, 1, 2};
  uint32_t size = 0;
  for (uint32_t i = 0; i < 16; ++i) {
    const uint32_t c = format.wide ? kWideOrder[i] : i;
    uint32_t type = format.Of(c);
    if (type == 16) continue;
    const uint32_t channel = kChannel[c];
    if (format.wide) type = channel == 8 ? 9 : channel == 7 ? type : 7;
    size += kFormatSize[type] ? kFormatSize[type] : 1000;
    if (!format.wide && channel == kTexture && c < kLastTexture && format.Of(c + 1) == type && PairOf(type)) {
      size += kFormatSize[type];
      type = PairOf(type);
      ++i;
    }
    layout.push_back({stream, channel, channel == 8 ? c - 4 : count[channel]++, type});
  }
  return size;
}

std::map<uint64_t, Format> g_formats;

uint32_t NameHash(const std::string& name) {
  uint32_t hash = 0;
  for (const char c : name) hash += uint8_t(c), hash += hash << 10, hash ^= hash >> 6;
  hash += hash << 3, hash ^= hash >> 11;
  return hash + (hash << 15);
}

void ReadEffects(const char* passes) {
  std::ifstream in(passes);
  for (std::string line; std::getline(in, line);)
    if (const std::string name = line.substr(0, line.find(' ')); !name.empty()) g_effects[NameHash(name)] = name;
}

bool NamedInCode(const std::string& name) {
  static const std::string code = [] {
    std::string text(g_image.begin(), g_image.end());
    for (char& c : text) c = char(std::tolower(uint8_t(c)));
    return text;
  }();
  const auto part = [](char c) { return std::isalnum(uint8_t(c)) || c == '_'; };
  for (size_t at = code.find(name); at != std::string::npos; at = code.find(name, at + 1))
    if (!part(code[at - 1]) && !part(code[at + name.size()])) return true;
  return false;
}

void ModelMaterials(const Bytes& d) {
  std::set<uint32_t> here;
  for (size_t at = 0; at + 4 <= d.size(); at += 4)
    if (const uint32_t word = Be32(d.data() + at); g_effects.count(word)) here.insert(word);
  for (const uint32_t effect : here) ++g_materials[effect];
}

void ModelLayouts(const Bytes& d) {
  for (size_t at = 0; at + 16 <= d.size(); at += 4) {
    const uint8_t* v = d.data() + at;
    const uint32_t mask = Be32(v);
    if (!(mask & 1) || mask >> 16 || v[5] > 3 || v[6] || uint32_t(__builtin_popcount(mask)) != v[7]) continue;
    const Format format{mask, uint64_t(Be32(v + 8)) << 32 | Be32(v + 12)};
    Layout layout;
    uint32_t count[9] = {};
    if (AddFormat(format, 0, count, layout) != v[4]) continue;
    Add(layout);
    g_formats[uint64_t(mask) << 48 ^ format.types] = format;
  }
}

bool Model(const std::string& path) {
  for (const char* ext : {".xdr", ".xdd", ".xft", ".xpt"})
    if (path.size() > 4 && path.compare(path.size() - 4, 4, ext) == 0) return true;
  return false;
}

bool WalkModels(FILE* f, uint64_t base, const std::string& prefix) {
  uint8_t head[16];
  if (!Read(f, base, head, 16) || memcmp(head, "RPF7", 4) != 0) return false;
  const uint32_t count = Be32(head + 4), names = Be32(head + 8) & 0x0FFFFFFF;
  Bytes toc(size_t(count) * 16 + names);
  if (!Read(f, base + 16, toc.data(), toc.size())) return false;
  Decrypt(toc.data(), toc.size());
  for (uint32_t i = 0; i < count; ++i) {
    const uint8_t* e = toc.data() + size_t(i) * 16;
    if (Be32(e) == 0x7FFFFF00u) continue;
    const uint32_t at = Be32(e + 4) & 0xFFFF;
    if (at >= names) return false;
    const char* n = reinterpret_cast<const char*>(toc.data()) + size_t(count) * 16 + at;
    const std::string path = prefix + std::string(n, strnlen(n, names - at));
    const uint64_t word = uint64_t(Be32(e)) << 32 | Be32(e + 4);
    const uint64_t data_at = base + uint64_t(uint32_t(word >> 40) & 0x7FFFFF) * 512;
    const uint32_t packed = uint32_t(word >> 16) & 0xFFFFFF;
    if (!(word >> 63)) {
      if (path.size() > 4 && path.compare(path.size() - 4, 4, ".rpf") == 0 && !packed && !Be32(e + 12))
        WalkModels(f, data_at, path + "/");
      continue;
    }
    if (!Model(path)) continue;
    ++g_models;
    Bytes data(packed), out;
    if (packed <= 16 || !Read(f, data_at, data.data(), packed)) {
      ++g_unread;
      continue;
    }
    data.erase(data.begin(), data.begin() + 16);
    const size_t full = gtav_xmem_lzx_size(data.data(), data.size());
    if (!full || !Lzx(data, out, full)) {
      fprintf(stderr, "cannot unpack %s\n", path.c_str());
      ++g_unread;
      continue;
    }
    ModelLayouts(out);
    ModelMaterials(out);
  }
  return true;
}

struct Value {
  bool stack;
  int64_t number;
  bool operator<(const Value& o) const { return stack != o.stack ? stack < o.stack : number < o.number; }
};
using Known = std::optional<Value>;

constexpr uint32_t kMostInstructions = 0x1800;

uint32_t CodeEnd() { return kImageBase + uint32_t(g_image.size() & ~size_t(3)); }

uint32_t BranchTarget(uint32_t at) { return at + uint32_t(int32_t(ImageWord(at) << 6) >> 6 & ~3); }

struct Straight {
  Known r[32];
  std::map<Value, Known> memory;
  std::map<Value, Format> formats;
  std::vector<std::vector<std::optional<Format>>> made;
  std::vector<Known> tables;
  uint32_t depth = 0;

  static Known Plus(const Known& v, int64_t by) { return v ? Known(Value{v->stack, v->stack ? v->number + by : int64_t(uint32_t(v->number + by))}) : v; }
  static Known Number(int64_t v) { return Value{false, int64_t(uint32_t(v))}; }

  void Run(uint32_t from, uint32_t to) {
    r[1] = Value{true, 0};
    for (uint32_t at = from; at < to; at += 4) Step(at);
  }

  uint32_t Given(uint32_t i) const { return r[i] && !r[i]->stack ? uint32_t(r[i]->number) : 0; }

  void SetFormat(uint32_t channel, uint32_t on, uint32_t type) { formats[*r[3]].Set(channel, r[on] && Given(on), type); }

  void Call(uint32_t target) {
    if (target == kFormatsToDeclaration) {
      std::vector<std::optional<Format>> streams;
      for (uint32_t i = 3; i < 7; ++i) {
        const auto known = r[i] ? formats.find(*r[i]) : formats.end();
        if (known != formats.end()) streams.push_back(known->second);
        else streams.push_back(r[i] && !r[i]->stack && !r[i]->number ? std::optional<Format>(Format{}) : std::nullopt);
      }
      made.push_back(streams);
    } else if (target == kCreateD3DDeclaration) {
      tables.push_back(r[3]);
    } else if (r[3]) {
      const uint32_t type = Given(5), texture = Given(6);
      if (target == kFormatClear) formats[*r[3]] = {};
      else if (target == kFormatPosition) SetFormat(0, 4, type != 16 ? type : texture ? 7 : 6);
      else if (target == kFormatNormal) SetFormat(3, 4, type != 16 ? type : 6);
      else if (target == kFormatColor) SetFormat(4, 4, type != 16 ? type : 9);
      else if (target == kFormatColor1) SetFormat(5, 4, type != 16 ? type : 9);
      else if (target == kFormatTexture) SetFormat(6 + Given(4), 5, texture != 16 ? texture : 5);
      else if (target == kFormatTangent) SetFormat(14 + Given(4), 5, texture != 16 ? texture : 6);
      else if (target == kFormatCopy && r[4] && formats.count(*r[4])) {
        formats[*r[3]] = formats[*r[4]];
        formats[*r[3]].wide = Given(5);
      } else if (formats.count(*r[3]) && depth < 3) {
        Known kept[32];
        std::copy(std::begin(r), std::end(r), kept);
        ++depth;
        for (uint32_t at = target; at < CodeEnd() && at < target + kMostInstructions && ImageWord(at) != kReturn; at += 4) Step(at);
        --depth;
        std::copy(kept + 14, kept + 32, r + 14);
        r[1] = kept[1];
      }
    }
  }

  void Step(uint32_t at) {
    const uint32_t w = ImageWord(at);
    const uint32_t op = w >> 26, rt = w >> 21 & 31, ra = w >> 16 & 31, rb = w >> 11 & 31, more = w >> 1 & 1023;
    const int32_t imm = int16_t(w);
    const uint32_t low = w & 0xFFFF;
    switch (op) {
      case 14: r[rt] = ra ? Plus(r[ra], imm) : Number(imm); return;
      case 15: r[rt] = ra ? Plus(r[ra], int64_t(imm) << 16) : Number(int64_t(imm) << 16); return;
      case 24:
        r[ra] = !low ? r[rt] : r[rt] && !r[rt]->stack ? Number(r[rt]->number | low) : Known();
        return;
      case 25: r[ra] = r[rt] && !r[rt]->stack ? Number(r[rt]->number | int64_t(low) << 16) : Known(); return;
      case 36: case 37: case 38: case 44: {
        const Known to = ra ? Plus(r[ra], imm) : Number(imm);
        if (to) memory[*to] = r[rt];
        if (op == 37) r[ra] = to;
        return;
      }
      case 62: {
        const Known to = Plus(r[ra], imm & ~3);
        if (to && !(w & 2)) memory[*to] = Known(), memory[*Plus(to, 4)] = r[rt];
        if (w & 1) r[ra] = to;
        return;
      }
      case 18:
        if (w & 1) Call(BranchTarget(at));
        if (w & 1)
          for (uint32_t i : {0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}) r[i].reset();
        return;
      case 20: case 21: case 23: case 28: case 29: case 30: r[ra].reset(); return;
      case 31:
        if (more == 444) {
          r[ra] = rt == rb ? r[rt] : Known();
        } else if (more == 266) {
          r[rt] = r[rb] && !r[rb]->stack ? Plus(r[ra], r[rb]->number) : Known();
        } else if (more == 28 || more == 60 || more == 124 || more == 284 || more == 316 || more == 412 || more == 476 || more == 24 ||
                   more == 536 || more == 792 || more == 824 || more == 26 || more == 58 || more == 922 || more == 954 || more == 986) {
          r[ra].reset();
        } else if (more != 151 && more != 183 && more != 215 && more != 247 && more != 407 && more != 439 && more != 149 && more != 181) {
          r[rt].reset();
        }
        return;
      case 7: case 8: case 12: case 13: case 32: case 33: case 34: case 35: case 40: case 41: case 42: case 46: case 58: r[rt].reset(); return;
      default: return;
    }
  }

  int64_t At(const Value& base, uint32_t offset) const {
    const auto it = memory.find(*Plus(base, offset));
    return it != memory.end() && it->second && !it->second->stack ? it->second->number : -1;
  }
};

Layout FromStores(const Straight& run, const Value& table, uint32_t count) {
  Layout layout;
  for (uint32_t i = 0; i < count; ++i) {
    int64_t word[kElementWords];
    for (uint32_t k = 0; k < kElementWords; ++k) word[k] = run.At(table, 4 * (kElementWords * i + k));
    if (word[4] < 0) return {};
    layout.push_back({uint32_t(std::max<int64_t>(word[0], 0)), uint32_t(std::max<int64_t>(word[1], 0)), uint32_t(std::max<int64_t>(word[2], 0)),
                      uint32_t(word[4])});
  }
  return layout;
}

Layout FromImage(uint32_t table, uint32_t count) {
  Layout layout;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t at = table + 4 * kElementWords * i;
    if (!ImageWord(at + 12)) return {};
    layout.push_back({ImageWord(at), ImageWord(at + 4), ImageWord(at + 8), ImageWord(at + 16)});
  }
  return layout;
}

Layout FromStart(uint32_t table, uint32_t count) {
  for (uint32_t at = kImageBase; at < CodeEnd(); at += 4) {
    const uint32_t w = ImageWord(at);
    if ((w & 0xFC1F0000u) != 0x3C000000u || ((w & 0xFFFF) != table >> 16 && (w & 0xFFFF) != (table >> 16) + 1)) continue;
    uint32_t from = at, to = at;
    while (from > at - 240 && ImageWord(from - 4) != kReturn) from -= 4;
    while (to < at + 1040 && ImageWord(to) != kReturn) to += 4;
    Straight run;
    run.Run(from, to);
    if (Layout layout = FromStores(run, Value{false, int64_t(table)}, count); !layout.empty()) return layout;
  }
  return {};
}

uint32_t FunctionOf(uint32_t at) {
  uint32_t from = at;
  while (from > at - 0x6000 && ImageWord(from) != kSaveLink) from -= 4;
  return from;
}

std::map<uint32_t, uint32_t> FunctionsCalling(uint32_t target) {
  std::map<uint32_t, uint32_t> functions;
  for (uint32_t at = kImageBase; at < CodeEnd(); at += 4) {
    const uint32_t w = ImageWord(at);
    if (w >> 26 == 18 && (w & 3) == 1 && BranchTarget(at) == target) functions[FunctionOf(at)] = at;
  }
  return functions;
}

void AddFormats(const std::vector<Format>& streams) {
  Layout layout;
  uint32_t count[9] = {};
  for (uint32_t s = 0; s < streams.size(); ++s) AddFormat(streams[s], s, count, layout);
  Add(layout);
}

bool FormatLayouts() {
  bool second = false;
  std::map<uint64_t, Format> alone, declared;
  const auto key = [](const Format& f) { return uint64_t(f.mask) << 48 ^ f.types; };
  for (const auto& [from, last] : FunctionsCalling(kFormatsToDeclaration)) {
    Straight run;
    run.Run(from, last + 4);
    for (const auto& streams : run.made) {
      std::vector<Format> known;
      for (const auto& stream : streams)
        if (stream) known.push_back(*stream);
      if (known.size() == streams.size()) AddFormats(known), declared[key(known[0])] = known[0];
      second |= !streams[0] && !streams[1];
    }
  }
  for (const auto& [from, last] : FunctionsCalling(kFormatPosition)) {
    Straight run;
    run.Run(from, last + 4);
    for (const auto& [at, format] : run.formats)
      if (format.mask == 1 && !declared.count(key(format))) alone[key(format)] = format;
  }
  g_from_code = false;
  for (const auto& [_, moved] : alone)
    for (const auto& [_, model] : g_formats) AddFormats({model, moved});
  printf("%zu formats of positions alone go beside a model's own\n", alone.size());
  return second && !alone.empty();
}

bool TableLayouts() {
  bool ok = true;
  for (const auto& [from, last] : FunctionsCalling(kCreateD3DDeclaration)) {
    if (last > kCreateDeclaration && last < kCreateDeclaration + 0x400) continue;
    Straight run;
    run.Run(from, last + 4);
    for (const Known& table : run.tables) {
      if (!table || table->stack) {
        fprintf(stderr, "a declaration's table not known in %08X\n", from);
        ok = false;
        continue;
      }
      std::string line;
      for (uint32_t at = uint32_t(table->number); ImageWord(at) >> 16 != 0xFF; at += 12) {
        char text[64];
        snprintf(text, sizeof text, "%s%u:%u:%08X:%u:%u", line.empty() ? "" : " ", ImageWord(at) >> 16, ImageWord(at) & 0xFFFF, ImageWord(at + 4),
                 ImageWord(at + 8) >> 16 & 255, ImageWord(at + 8) >> 8 & 255);
        line += text;
      }
      g_layouts[line] |= g_from_code;
    }
  }
  return ok;
}

bool CodeLayouts() {
  long calls = 0, built = 0, missed = 0;
  for (uint32_t at = kImageBase; at < CodeEnd(); at += 4) {
    const uint32_t w = ImageWord(at);
    if (w >> 26 != 18 || (w & 3) != 1 || BranchTarget(at) != kCreateDeclaration) continue;
    ++calls;
    const uint32_t from = FunctionOf(at);
    Straight run;
    run.Run(from, at);
    const Known table = run.r[3], count = run.r[4];
    if (!count) {
      ++built;
      continue;
    }
    Layout layout;
    if (table && !count->stack && count->number > 0 && count->number <= kMostElements) {
      const uint32_t n = uint32_t(count->number);
      layout = FromStores(run, *table, n);
      if (layout.empty() && !table->stack) layout = FromImage(uint32_t(table->number), n);
      if (layout.empty() && !table->stack) layout = FromStart(uint32_t(table->number), n);
    }
    if (layout.empty()) {
      fprintf(stderr, "no elements known at %08X\n", at);
      ++missed;
      continue;
    }
    Add(layout);
  }
  printf("%ld vertex declarations made in code, %ld from a model's format, %ld not read\n", calls, built, missed);
  return calls && built == 1 && !missed;
}

}

int main(int argc, char** argv) {
  if (argc < 6) {
    fprintf(stderr, "usage: gtav_vertex_layouts <renut_image.bin> <vertex_layouts.txt> <effect_passes.txt> <code_effects.txt> <xbox360a.rpf> [part0.rpf ...]\n");
    return 2;
  }
  g_image = ReadAll(argv[1]);
  uint8_t key[32] = {};
  if (!KeyFromImage(g_image, key)) {
    fprintf(stderr, "%s is not GTA V's TU 27 image: the archive key was not found\n", argv[1]);
    return 1;
  }
  g_rounds = rijndaelKeySetupDec(g_rk, key, 256);
  bool ok = CodeLayouts();
  ok = TableLayouts() && ok;
  g_from_code = false;
  ReadEffects(argv[3]);
  for (int i = 5; i < argc; ++i) {
    FILE* f = fopen(argv[i], "rb");
    if (!f || !WalkModels(f, 0, std::string(argv[i]) + "/")) {
      fprintf(stderr, "%s is not a readable RPF7 archive\n", argv[i]);
      return 1;
    }
    fclose(f);
  }
  g_from_code = true;
  ok = FormatLayouts() && ok;
  std::ofstream out(argv[2]);
  for (const auto& [line, from_code] : g_layouts) out << line << (from_code ? " code\n" : "\n");
  std::set<std::string> by_code;
  for (const auto& [hash, name] : g_effects)
    if (g_materials[hash] <= kMetByChance && NamedInCode(name)) by_code.insert(name);
  std::ofstream effects(argv[4]);
  for (const std::string& name : by_code) effects << name << "\n";
  printf("%zu of %zu effects are named in the code and no model's material, written to %s\n", by_code.size(), g_effects.size(), argv[4]);
  printf("%ld models, %ld not read, %zu vertex layouts written to %s\n", g_models, g_unread, g_layouts.size(), argv[2]);
  return ok && !g_unread && !g_effects.empty() ? 0 : 1;
}
