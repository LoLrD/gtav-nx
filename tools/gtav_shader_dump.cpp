#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <string>
#include <vector>

extern "C" {
#include "lzx.h"
#include "mspack.h"
#include "rijndael-alg-fst.h"
}
#define XXH_INLINE_ALL
#include "xxhash.h"

namespace {

constexpr uint32_t kImageBase = 0x82000000;
constexpr uint32_t kKeyAddress = 0x83D2FEF8;
constexpr uint32_t kKeyWriters[16] = {0x8383E7D8, 0x83834AC0, 0x83835588, 0x8382ABF8, 0x83836748, 0x83836A00,
                                      0x83836B78, 0x838393C8, 0x8383B0E0, 0x83839AD0, 0x838430E0, 0x83840010,
                                      0x83852580, 0x838524B0, 0x838517C0, 0x83853E20};

uint32_t g_rk[60];
int g_rounds;
std::string g_out;
std::set<std::string> g_written;
long g_files, g_containers;

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

std::vector<uint8_t> ReadAll(const char* path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    fprintf(stderr, "cannot open %s\n", path);
    exit(1);
  }
  return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

bool KeyFromImage(const std::vector<uint8_t>& image, uint8_t key[32]) {
  std::set<uint32_t> seen;
  for (uint32_t func : kKeyWriters) {
    int64_t regs[32];
    for (auto& r : regs) r = -1;
    size_t at = func - kImageBase;
    for (int k = 0; k < 8; ++k) {
      if (at + 4 * k + 4 > image.size()) return false;
      uint32_t w = Be32(image.data() + at + 4 * k);
      if (w == 0x4E800020) break;
      uint32_t op = w >> 26, rt = (w >> 21) & 31, ra = (w >> 16) & 31;
      int32_t imm = int16_t(w & 0xFFFF);
      if (op == 15 && ra == 0) {
        regs[rt] = uint32_t(imm) << 16;
      } else if (op == 14) {
        if (ra == 0) {
          regs[rt] = uint32_t(imm) & 0xFFFF;
        } else {
          if (regs[ra] < 0) return false;
          regs[rt] = uint32_t(regs[ra] + imm);
        }
      } else if (op == 44) {
        if (regs[ra] < 0 || regs[rt] < 0) return false;
        uint32_t off = uint32_t(regs[ra] + imm) - kKeyAddress;
        if (off >= 32 || off % 2) return false;
        key[off] = uint8_t(regs[rt] >> 8);
        key[off + 1] = uint8_t(regs[rt]);
        seen.insert(off);
      } else {
        return false;
      }
    }
  }
  return seen.size() == 16;
}

void Decrypt(uint8_t* d, size_t n) {
  for (size_t i = 0; i + 16 <= n; i += 16) rijndaelDecrypt(g_rk, g_rounds, d + i, d + i);
}

struct MemFile {
  uint8_t* buf;
  off_t size;
  off_t off;
};

int MemRead(mspack_file* f, void* b, int n) {
  auto* m = reinterpret_cast<MemFile*>(f);
  off_t r = m->size - m->off;
  if (r > n) r = n;
  if (r < 0) r = 0;
  memcpy(b, m->buf + m->off, size_t(r));
  m->off += r;
  return int(r);
}

int MemWriteOut(mspack_file* f, void* b, int n) {
  auto* m = reinterpret_cast<MemFile*>(f);
  off_t r = m->size - m->off;
  if (r > n) r = n;
  if (r < 0) r = 0;
  memcpy(m->buf + m->off, b, size_t(r));
  m->off += r;
  return int(r);
}

void* Alloc(mspack_system*, size_t n) { return calloc(n, 1); }
void Free(void* p) { free(p); }
void Copy(void* s, void* d, size_t n) { memcpy(d, s, n); }

std::vector<uint8_t> StripXMem(const std::vector<uint8_t>& d) {
  std::vector<uint8_t> raw;
  size_t at = 0;
  while (at + 2 <= d.size()) {
    size_t size;
    if (d[at] == 0xFF) {
      if (at + 5 > d.size()) break;
      size = size_t(d[at + 3]) << 8 | d[at + 4];
      at += 5;
    } else {
      size = size_t(d[at]) << 8 | d[at + 1];
      at += 2;
    }
    if (size == 0 || at + size > d.size()) break;
    raw.insert(raw.end(), d.begin() + long(at), d.begin() + long(at + size));
    at += size;
  }
  return raw;
}

bool Lzx(const std::vector<uint8_t>& packed, std::vector<uint8_t>& out, size_t full) {
  std::vector<uint8_t> in = StripXMem(packed);
  mspack_system sys{};
  sys.read = MemRead;
  sys.write = MemWriteOut;
  sys.alloc = Alloc;
  sys.free = Free;
  sys.copy = Copy;
  out.assign(full, 0);
  MemFile src{in.data(), off_t(in.size()), 0};
  MemFile dst{out.data(), off_t(full), 0};
  lzxd_stream* s = lzxd_init(&sys, reinterpret_cast<mspack_file*>(&src), reinterpret_cast<mspack_file*>(&dst), 16, 0,
                             0x8000, off_t(full), 0);
  if (!s) return false;
  int r = lzxd_decompress(s, off_t(full));
  lzxd_free(s);
  return r == 0;
}

void WriteContainers(const std::vector<uint8_t>& d) {
  size_t at = 0;
  while (at + 12 <= d.size()) {
    uint32_t magic = Be32(d.data() + at);
    if ((magic & ~1u) != 0x102A1100u) {
      at++;
      continue;
    }
    uint64_t size = uint64_t(Be32(d.data() + at + 4)) + Be32(d.data() + at + 8);
    if (size < 12 || size > (16u << 20) || at + size > d.size()) {
      at++;
      continue;
    }
    char name[64];
    snprintf(name, sizeof name, "%s_%016llx.bin", (magic & 1) ? "vs" : "ps",
             static_cast<unsigned long long>(XXH3_64bits(d.data() + at, size_t(size))));
    g_containers++;
    if (g_written.insert(name).second) {
      std::ofstream(g_out + "/" + name, std::ios::binary)
          .write(reinterpret_cast<const char*>(d.data() + at), std::streamsize(size));
    }
    at += size_t(size);
  }
}

bool Read(FILE* f, uint64_t off, uint8_t* out, size_t n) {
  return fseeko(f, off_t(off), SEEK_SET) == 0 && fread(out, 1, n, f) == n;
}

bool Wanted(const std::string& path) {
  return path.find("fxl_final_final/") != std::string::npos && path.size() > 4 &&
         path.compare(path.size() - 4, 4, ".fxc") == 0;
}

bool Walk(FILE* f, uint64_t base, const std::string& prefix) {
  uint8_t hdr[16];
  if (!Read(f, base, hdr, 16) || memcmp(hdr, "RPF7", 4) != 0) return false;
  uint32_t count = Be32(hdr + 4), names = Be32(hdr + 8) & 0x0FFFFFFF;
  std::vector<uint8_t> toc(size_t(count) * 16 + names);
  if (!Read(f, base + 16, toc.data(), toc.size())) return false;
  Decrypt(toc.data(), toc.size());
  auto entry = [&](uint32_t i) { return toc.data() + size_t(i) * 16; };
  auto is_dir = [&](uint32_t i) { return Be32(entry(i)) == 0x7FFFFF00u; };
  auto name = [&](uint32_t i) {
    uint32_t at = is_dir(i) ? Be32(entry(i) + 4) : (Be32(entry(i) + 4) & 0xFFFF);
    if (at >= names) return std::string("?");
    const char* n = reinterpret_cast<const char*>(toc.data()) + size_t(count) * 16 + at;
    return std::string(n, strnlen(n, names - at));
  };
  if (!count || !is_dir(0)) return false;
  bool ok = true;
  std::function<void(uint32_t, const std::string&)> walk = [&](uint32_t dir, const std::string& p) {
    uint32_t first = Be32(entry(dir) + 8), n = Be32(entry(dir) + 12);
    if (first > count || n > count - first) return;
    for (uint32_t i = first; i < first + n; ++i) {
      std::string path = p + name(i);
      if (is_dir(i)) {
        walk(i, path + "/");
        continue;
      }
      const uint8_t* e = entry(i);
      uint64_t word = uint64_t(Be32(e)) << 32 | Be32(e + 4);
      bool resource = (word >> 63) & 1;
      uint64_t data_at = base + uint64_t(uint32_t(word >> 40) & 0x7FFFFF) * 512;
      uint32_t packed = uint32_t(word >> 16) & 0xFFFFFF;
      uint32_t full = Be32(e + 8);
      bool encrypted = !resource && Be32(e + 12) != 0;
      if (resource) continue;
      size_t dot = path.find_last_of('.');
      if (dot != std::string::npos && path.compare(dot, 4, ".rpf") == 0 && path.size() == dot + 4) {
        if (!packed && !encrypted) Walk(f, data_at, path + "/");
        continue;
      }
      if (!Wanted(path)) continue;
      std::vector<uint8_t> data(packed ? packed : full);
      if (!Read(f, data_at, data.data(), data.size())) {
        fprintf(stderr, "cannot read %s\n", path.c_str());
        ok = false;
        continue;
      }
      if (encrypted) Decrypt(data.data(), data.size());
      g_files++;
      if (!packed) {
        WriteContainers(data);
        continue;
      }
      std::vector<uint8_t> out;
      if (!Lzx(data, out, full)) {
        fprintf(stderr, "cannot unpack %s\n", path.c_str());
        ok = false;
        continue;
      }
      WriteContainers(out);
    }
  };
  walk(0, prefix);
  return ok;
}

}

int main(int argc, char** argv) {
  if (argc < 4) {
    fprintf(stderr, "usage: gtav_shader_dump <renut_image.bin> <out dir> <common.rpf> [update.rpf ...]\n");
    return 2;
  }
  uint8_t key[32] = {};
  if (!KeyFromImage(ReadAll(argv[1]), key)) {
    fprintf(stderr, "%s is not GTA V's TU 27 image: the archive key was not found\n", argv[1]);
    return 1;
  }
  g_rounds = rijndaelKeySetupDec(g_rk, key, 256);
  g_out = argv[2];
  bool ok = true;
  for (int i = 3; i < argc; ++i) {
    FILE* f = fopen(argv[i], "rb");
    if (!f) {
      fprintf(stderr, "cannot open %s\n", argv[i]);
      return 1;
    }
    std::string base = argv[i];
    base = base.substr(base.find_last_of('/') + 1);
    if (!Walk(f, 0, base + "/")) {
      fprintf(stderr, "%s is not a readable RPF7 archive\n", argv[i]);
      ok = false;
    }
    fclose(f);
  }
  printf("%ld effect files, %ld shaders, %zu written to %s\n", g_files, g_containers, g_written.size(), g_out.c_str());
  return ok ? 0 : 1;
}
