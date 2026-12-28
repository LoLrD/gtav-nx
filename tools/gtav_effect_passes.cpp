#define main ShaderDumpMain
#include "gtav_shader_dump.cpp"
#undef main

#include <stdexcept>

namespace {

using Bytes = std::vector<uint8_t>;

std::set<std::string> g_passes;
long g_effects;

struct Reader {
  const Bytes& d;
  size_t at = 0;

  const uint8_t* Take(size_t n) {
    if (n > d.size() - at) throw std::runtime_error("cut short");
    at += n;
    return d.data() + at - n;
  }
  uint32_t Byte() { return *Take(1); }
  uint32_t Word() {
    const uint8_t* p = Take(4);
    return uint32_t(p[3]) << 24 | uint32_t(p[2]) << 16 | uint32_t(p[1]) << 8 | p[0];
  }
  std::string Text() {
    const uint32_t n = Byte();
    const char* p = reinterpret_cast<const char*>(Take(n));
    if (!n || p[n - 1]) throw std::runtime_error("not a name");
    for (uint32_t i = 0; i + 1 < n; ++i)
      if (p[i] < ' ' || p[i] > '~') throw std::runtime_error("not a name");
    return std::string(p, n - 1);
  }
};

struct Pass {
  std::string technique;
  uint32_t vertex, pixel;
};

std::vector<std::string> Programs(Reader& r) {
  std::vector<std::string> hashes(r.Byte());
  for (std::string& hash : hashes) {
    r.Text();
    for (uint32_t variables = r.Byte(); variables; --variables) r.Text();
    const uint32_t size = r.Word();
    const uint8_t* program = r.Take(size);
    char name[17] = "0000000000000000";
    if (size) snprintf(name, sizeof name, "%016llX", static_cast<unsigned long long>(XXH3_64bits(program, size)));
    hash = name;
  }
  return hashes;
}

std::vector<Pass> Techniques(Reader r) {
  std::vector<Pass> passes;
  for (uint32_t techniques = r.Byte(); techniques; --techniques) {
    const std::string name = r.Text();
    for (uint32_t n = r.Byte(); n; --n) {
      const uint8_t* stages = r.Take(6);
      passes.push_back({name, stages[0], stages[1]});
      r.Take(size_t(r.Byte()) * 8);
    }
  }
  if (r.at != r.d.size()) throw std::runtime_error("not the techniques");
  return passes;
}

std::vector<Pass> FindTechniques(Reader r) {
  for (; r.at < r.d.size(); ++r.at) {
    try {
      std::vector<Pass> passes = Techniques(r);
      if (!passes.empty()) return passes;
    } catch (const std::runtime_error&) {
    }
  }
  return {};
}

void TakeEffect(const std::string& path, const Bytes& d) {
  const size_t name = path.find_last_of('/') + 1;
  const std::string effect = path.substr(name, path.size() - name - 4);
  Reader r{d, 8};
  for (uint32_t presets = r.Byte(); presets; --presets) {
    r.Text();
    r.Take(5);
  }
  const std::vector<std::string> vertex = Programs(r), pixel = Programs(r);
  for (const Pass& pass : FindTechniques(r))
    g_passes.insert(effect + " " + pass.technique + " " + vertex.at(pass.vertex) + " " + pixel.at(pass.pixel) + "\n");
  ++g_effects;
}

void WalkEffects(FILE* f, uint64_t base, const std::string& prefix) {
  uint8_t header[16];
  if (!Read(f, base, header, 16) || memcmp(header, "RPF7", 4) != 0) throw std::runtime_error(prefix + " is not an RPF7 archive");
  const uint32_t count = Be32(header + 4), names = Be32(header + 8) & 0x0FFFFFFF;
  Bytes toc(size_t(count) * 16 + names);
  if (!Read(f, base + 16, toc.data(), toc.size())) throw std::runtime_error(prefix + " cannot be read");
  Decrypt(toc.data(), toc.size());
  std::function<void(uint32_t, const std::string&)> walk = [&](uint32_t folder, const std::string& at) {
    const uint8_t* own = toc.data() + size_t(folder) * 16;
    for (uint32_t i = Be32(own + 8), end = i + Be32(own + 12); i < end; ++i) {
      const uint8_t* e = toc.data() + size_t(i) * 16;
      const bool is_folder = Be32(e) == 0x7FFFFF00u;
      const uint32_t name = is_folder ? Be32(e + 4) : Be32(e + 4) & 0xFFFF;
      const std::string path = at + reinterpret_cast<const char*>(toc.data() + size_t(count) * 16 + name);
      if (is_folder) {
        walk(i, path + "/");
        continue;
      }
      const uint64_t word = uint64_t(Be32(e)) << 32 | Be32(e + 4), start = base + uint64_t(uint32_t(word >> 40) & 0x7FFFFF) * 512;
      const uint32_t packed = uint32_t(word >> 16) & 0xFFFFFF, full = Be32(e + 8);
      const bool resource = word >> 63, encrypted = !resource && Be32(e + 12);
      if (resource) continue;
      if (path.ends_with(".rpf")) {
        if (!packed && !encrypted) WalkEffects(f, start, path + "/");
        continue;
      }
      if (!Wanted(path)) continue;
      Bytes data(packed ? packed : full), out;
      if (!Read(f, start, data.data(), data.size())) throw std::runtime_error(path + " cannot be read");
      if (encrypted) Decrypt(data.data(), data.size());
      if (packed && !Lzx(data, out, full)) throw std::runtime_error(path + " cannot be unpacked");
      TakeEffect(path, packed ? out : data);
    }
  };
  walk(0, prefix);
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: gtav_effect_passes <renut_image.bin> <effect_passes.txt> <common.rpf> [update.rpf ...]\n");
    return 2;
  }
  uint8_t key[32] = {};
  if (!KeyFromImage(ReadAll(argv[1]), key)) {
    fprintf(stderr, "%s is not GTA V's TU 27 image: the archive key was not found\n", argv[1]);
    return 1;
  }
  g_rounds = rijndaelKeySetupDec(g_rk, key, 256);
  for (int i = 3; i < argc; ++i) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) {
      fprintf(stderr, "cannot open %s\n", argv[i]);
      return 1;
    }
    WalkEffects(f, 0, std::string(argv[i]) + "/");
    fclose(f);
  }
  std::ofstream out(argv[2], std::ios::binary);
  for (const std::string& pass : g_passes) out << pass;
  printf("%ld effect files, %zu passes -> %s\n", g_effects, g_passes.size(), argv[2]);
  return 0;
}
