#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

extern "C" {
#include "lzx.h"
#include "mspack.h"
#include "rijndael-alg-fst.h"
}
#include "zstd.h"

namespace {

constexpr uint32_t kImageBase = 0x82000000;
constexpr uint32_t kKeyAddress = 0x83D2FEF8;
constexpr uint32_t kKeyWriters[16] = {0x8383E7D8, 0x83834AC0, 0x83835588, 0x8382ABF8, 0x83836748, 0x83836A00,
                                      0x83836B78, 0x838393C8, 0x8383B0E0, 0x83839AD0, 0x838430E0, 0x83840010,
                                      0x83852580, 0x838524B0, 0x838517C0, 0x83853E20};
constexpr uint32_t kDirectory = 0x7FFFFF00;
constexpr uint64_t kBlock = 512;
constexpr uint64_t kMaxBlock = 0x7FFFFF;
constexpr uint32_t kBig = 0xFFFFFF;
constexpr uint32_t kHeader = 16;
constexpr uint32_t kXMemFrame = 0x8000;
constexpr int kLevel = 19;
constexpr int kWindowLog = 17;
constexpr uint8_t kZstdMagic[4] = {0x28, 0xB5, 0x2F, 0xFD};

uint32_t g_dec[60], g_enc[60];
int g_rounds;

uint32_t Be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

void Put32(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}

[[noreturn]] void Fail(const std::string& what) {
  fprintf(stderr, "gtav_repack: %s\n", what.c_str());
  exit(1);
}

std::vector<uint8_t> ReadAll(const char* path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) Fail(std::string("cannot open ") + path);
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
  for (size_t i = 0; i + 16 <= n; i += 16) rijndaelDecrypt(g_dec, g_rounds, d + i, d + i);
}

void Encrypt(uint8_t* d, size_t n) {
  for (size_t i = 0; i + 16 <= n; i += 16) rijndaelEncrypt(g_enc, g_rounds, d + i, d + i);
}

void ReadAt(int fd, uint64_t at, uint8_t* out, size_t n) {
  while (n) {
    ssize_t r = pread(fd, out, n, off_t(at));
    if (r <= 0) Fail("read error");
    out += r, at += uint64_t(r), n -= size_t(r);
  }
}

void WriteAt(int fd, uint64_t at, const uint8_t* data, size_t n) {
  while (n) {
    ssize_t r = pwrite(fd, data, n, off_t(at));
    if (r <= 0) Fail("write error");
    data += r, at += uint64_t(r), n -= size_t(r);
  }
}

uint64_t Align(uint64_t v) { return (v + kBlock - 1) / kBlock * kBlock; }

struct MemFile {
  uint8_t* buf;
  off_t size;
  off_t off;
};

int MemRead(mspack_file* f, void* b, int n) {
  auto* m = reinterpret_cast<MemFile*>(f);
  off_t r = std::max<off_t>(0, std::min<off_t>(m->size - m->off, n));
  memcpy(b, m->buf + m->off, size_t(r));
  m->off += r;
  return int(r);
}

int MemWrite(mspack_file* f, void* b, int n) {
  auto* m = reinterpret_cast<MemFile*>(f);
  off_t r = std::max<off_t>(0, std::min<off_t>(m->size - m->off, n));
  memcpy(m->buf + m->off, b, size_t(r));
  m->off += r;
  return int(r);
}

void* Alloc(mspack_system*, size_t n) { return calloc(n, 1); }
void Free(void* p) { free(p); }
void Copy(void* s, void* d, size_t n) { memcpy(d, s, n); }

bool UnpackLzx(const uint8_t* d, size_t n, std::vector<uint8_t>& out) {
  std::vector<uint8_t> raw;
  size_t full = 0, at = 0;
  while (at + 2 <= n) {
    size_t size, frame = kXMemFrame;
    if (d[at] == 0xFF) {
      if (at + 5 > n) return false;
      frame = size_t(d[at + 1]) << 8 | d[at + 2];
      size = size_t(d[at + 3]) << 8 | d[at + 4];
      at += 5;
    } else {
      size = size_t(d[at]) << 8 | d[at + 1];
      at += 2;
    }
    if (!size) break;
    if (at + size > n) return false;
    raw.insert(raw.end(), d + at, d + at + size);
    full += frame;
    at += size;
  }
  out.assign(full, 0);
  mspack_system sys{};
  sys.read = MemRead;
  sys.write = MemWrite;
  sys.alloc = Alloc;
  sys.free = Free;
  sys.copy = Copy;
  MemFile src{raw.data(), off_t(raw.size()), 0};
  MemFile dst{out.data(), off_t(out.size()), 0};
  lzxd_stream* s = lzxd_init(&sys, reinterpret_cast<mspack_file*>(&src), reinterpret_cast<mspack_file*>(&dst), 16, 0,
                             kXMemFrame, off_t(out.size()), 0);
  if (!s) return false;
  int r = lzxd_decompress(s, off_t(out.size()));
  lzxd_free(s);
  return r == 0;
}

bool IsZstd(const uint8_t* d, size_t n) { return n >= 4 && memcmp(d, kZstdMagic, 4) == 0; }

bool UnpackZstd(const uint8_t* d, size_t n, std::vector<uint8_t>& out) {
  unsigned long long full = ZSTD_getFrameContentSize(d, n);
  if (full == ZSTD_CONTENTSIZE_UNKNOWN || full == ZSTD_CONTENTSIZE_ERROR) return false;
  out.assign(size_t(full), 0);
  size_t r = ZSTD_decompress(out.data(), out.size(), d, n);
  return !ZSTD_isError(r) && r == out.size();
}

bool Unpack(const uint8_t* d, size_t n, std::vector<uint8_t>& out) {
  return IsZstd(d, n) ? UnpackZstd(d, n, out) : UnpackLzx(d, n, out);
}

struct Entry {
  uint64_t word;
  uint32_t e8, e12;
  bool Resource() const { return word >> 63; }
  uint64_t Block() const { return (word >> 40) & kMaxBlock; }
  uint32_t Packed() const { return uint32_t(word >> 16) & 0xFFFFFF; }
  bool Encrypted() const { return !Resource() && e12; }
};

struct Archive {
  uint64_t in_at = 0, out_at = 0;
  uint8_t header[16];
  uint32_t count = 0, names = 0;
  std::vector<uint8_t> toc;
  Archive* parent = nullptr;
  uint32_t parent_index = 0;
  std::string name;

  uint8_t* Raw(uint32_t i) { return toc.data() + size_t(i) * 16; }
  bool IsDirectory(uint32_t i) { return Be32(Raw(i)) == kDirectory; }
  Entry Get(uint32_t i) { return {uint64_t(Be32(Raw(i))) << 32 | Be32(Raw(i) + 4), Be32(Raw(i) + 8), Be32(Raw(i) + 12)}; }
  void Set(uint32_t i, const Entry& e) {
    Put32(Raw(i), uint32_t(e.word >> 32));
    Put32(Raw(i) + 4, uint32_t(e.word));
    Put32(Raw(i) + 8, e.e8);
    Put32(Raw(i) + 12, e.e12);
  }
  std::string Name(uint32_t i) {
    uint32_t at = IsDirectory(i) ? Be32(Raw(i) + 4) : (Be32(Raw(i) + 4) & 0xFFFF);
    if (at >= names) return "?";
    const char* n = reinterpret_cast<const char*>(toc.data()) + size_t(count) * 16 + at;
    return std::string(n, strnlen(n, names - at));
  }
  uint64_t TocEnd() const { return kHeader + uint64_t(count) * 16 + names; }
};

std::unique_ptr<Archive> OpenArchive(int fd, uint64_t at, Archive* parent, uint32_t parent_index, std::string name) {
  auto a = std::make_unique<Archive>();
  a->in_at = at;
  a->parent = parent;
  a->parent_index = parent_index;
  a->name = std::move(name);
  ReadAt(fd, at, a->header, kHeader);
  if (memcmp(a->header, "RPF7", 4) != 0) Fail(a->name + " is not an RPF7 archive");
  a->count = Be32(a->header + 4);
  a->names = Be32(a->header + 8) & 0x0FFFFFFF;
  a->toc.resize(size_t(a->count) * 16 + a->names);
  ReadAt(fd, at + kHeader, a->toc.data(), a->toc.size());
  Decrypt(a->toc.data(), a->toc.size());
  if (!a->count || !a->IsDirectory(0)) Fail(a->name + ": the table of contents does not decrypt with this key");
  return a;
}

bool NestedArchive(Archive& a, uint32_t i) {
  const Entry e = a.Get(i);
  const std::string n = a.Name(i);
  return !e.Resource() && !e.Packed() && !e.Encrypted() && n.size() > 4 && n.compare(n.size() - 4, 4, ".rpf") == 0;
}

uint32_t BigSize(int fd, uint64_t at) {
  uint8_t h[16];
  ReadAt(fd, at, h, 16);
  return uint32_t(h[7]) | uint32_t(h[14]) << 8 | uint32_t(h[5]) << 16 | uint32_t(h[2]) << 24;
}

uint32_t StoredSize(int fd, Archive& a, uint32_t i) {
  const Entry e = a.Get(i);
  if (e.Resource() && e.Packed() == kBig) return BigSize(fd, a.in_at + e.Block() * kBlock);
  if (e.Packed()) return e.Packed();
  if (e.Resource()) Fail(a.name + a.Name(i) + ": an uncompressed resource");
  return e.e8;
}

enum class Kind { Open, Close, Copy, Pack, Same };

struct Item {
  Kind kind;
  Archive* archive;
  uint32_t index = 0;
  Archive* child = nullptr;
  uint32_t same = 0;
  uint64_t in_at = 0;
  uint32_t size = 0;
  std::vector<uint8_t> data;
  bool packed = false;
  bool encrypted = false;
  bool unreadable = false;
  bool ready = false;
};

struct Plan {
  int fd;
  std::vector<std::unique_ptr<Archive>> archives;
  std::deque<Item> items;

  void Add(Archive* a) {
    items.push_back({Kind::Open, a});
    std::vector<uint32_t> files;
    for (uint32_t i = 0; i < a->count; ++i)
      if (!a->IsDirectory(i)) files.push_back(i);
    std::stable_sort(files.begin(), files.end(),
                     [&](uint32_t x, uint32_t y) { return a->Get(x).Block() < a->Get(y).Block(); });
    for (size_t k = 0; k < files.size(); ++k) {
      const uint32_t i = files[k];
      const Entry e = a->Get(i);
      if (k && a->Get(files[k - 1]).word >> 16 == e.word >> 16 && a->Get(files[k - 1]).e8 == e.e8 &&
          !NestedArchive(*a, i)) {
        items.push_back({Kind::Same, a, i});
        items.back().same = files[k - 1];
        continue;
      }
      const uint64_t at = a->in_at + e.Block() * kBlock;
      if (NestedArchive(*a, i)) {
        archives.push_back(OpenArchive(fd, at, a, i, a->name + a->Name(i) + "/"));
        Add(archives.back().get());
        continue;
      }
      Item item{e.Packed() && e.Packed() != kBig ? Kind::Pack : Kind::Copy, a, i};
      item.in_at = at;
      item.size = StoredSize(fd, *a, i);
      items.push_back(std::move(item));
    }
    items.push_back({Kind::Close, a});
  }
};

void Pack(int fd, ZSTD_CCtx* c, Item& item, std::atomic<size_t>& lzx_like_zstd) {
  const Entry e = item.archive->Get(item.index);
  std::vector<uint8_t> stored(item.size);
  ReadAt(fd, item.in_at, stored.data(), stored.size());
  if (e.Encrypted()) Decrypt(stored.data(), stored.size());
  const uint32_t skip = e.Resource() ? kHeader : 0;
  if (stored.size() < skip) Fail(item.archive->name + item.archive->Name(item.index) + ": too short");
  std::vector<uint8_t> raw;
  bool unpacked = UnpackLzx(stored.data() + skip, stored.size() - skip, raw);
  if (!unpacked && e.Resource()) {
    Decrypt(stored.data(), stored.size());
    item.encrypted = true;
    unpacked = UnpackLzx(stored.data() + skip, stored.size() - skip, raw);
  }
  if (!unpacked) {
    ReadAt(fd, item.in_at, stored.data(), stored.size());
    item.data = std::move(stored);
    item.unreadable = true;
    return;
  }
  if (IsZstd(stored.data() + skip, stored.size() - skip)) lzx_like_zstd++;
  if (!e.Resource() && raw.size() != e.e8)
    Fail(item.archive->name + item.archive->Name(item.index) + ": unpacked size differs from the table");
  std::vector<uint8_t> packed(skip + ZSTD_compressBound(raw.size()));
  size_t n = ZSTD_compress2(c, packed.data() + skip, packed.size() - skip, raw.data(), raw.size());
  if (ZSTD_isError(n)) Fail(std::string("zstd: ") + ZSTD_getErrorName(n));
  packed.resize(skip + n);
  std::vector<uint8_t> back;
  if (!UnpackZstd(packed.data() + skip, n, back) || back != raw)
    Fail(item.archive->name + item.archive->Name(item.index) + ": zstd round trip differs");
  if (packed.size() >= kBig) {
    ReadAt(fd, item.in_at, stored.data(), stored.size());
    item.data = std::move(stored);
    return;
  }
  memcpy(packed.data(), stored.data(), skip);
  if (item.encrypted) Encrypt(packed.data(), packed.size());
  item.data = std::move(packed);
  item.packed = true;
}

int Repack(const char* in_path, const char* out_path, unsigned threads) {
  const int in = open(in_path, O_RDONLY);
  if (in < 0) Fail(std::string("cannot open ") + in_path);
  Plan plan{in};
  std::string base = in_path;
  base = base.substr(base.find_last_of('/') + 1);
  plan.archives.push_back(OpenArchive(in, 0, nullptr, 0, base + "/"));
  plan.Add(plan.archives.front().get());
  size_t jobs = 0;
  uint64_t before = 0;
  for (auto& item : plan.items) {
    if (item.kind == Kind::Pack) jobs++;
    if (item.kind == Kind::Pack || item.kind == Kind::Copy) before += item.size;
  }
  if (!jobs) {
    close(in);
    printf("%s: nothing to pack\n", base.c_str());
    return 3;
  }
  const int out = open(out_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (out < 0) Fail(std::string("cannot create ") + out_path);

  std::mutex m;
  std::condition_variable cv;
  size_t next = 0, written = 0;
  const size_t window = size_t(threads) * 4;
  std::atomic<size_t> lzx_like_zstd{0};
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < threads; ++t)
    pool.emplace_back([&] {
      ZSTD_CCtx* c = ZSTD_createCCtx();
      ZSTD_CCtx_setParameter(c, ZSTD_c_compressionLevel, kLevel);
      ZSTD_CCtx_setParameter(c, ZSTD_c_windowLog, kWindowLog);
      ZSTD_CCtx_setParameter(c, ZSTD_c_contentSizeFlag, 1);
      ZSTD_CCtx_setParameter(c, ZSTD_c_checksumFlag, 0);
      while (true) {
        size_t k;
        {
          std::unique_lock lock(m);
          while (true) {
            while (next < plan.items.size() && plan.items[next].kind != Kind::Pack) next++;
            if (next >= plan.items.size()) {
              ZSTD_freeCCtx(c);
              return;
            }
            if (next < written + window) break;
            cv.wait(lock);
          }
          k = next++;
        }
        Pack(in, c, plan.items[k], lzx_like_zstd);
        {
          std::lock_guard lock(m);
          plan.items[k].ready = true;
        }
        cv.notify_all();
      }
    });

  const auto started = std::chrono::steady_clock::now();
  auto last = started;
  uint64_t pos = 0, after = 0;
  size_t repacked = 0, kept = 0, unreadable = 0, done_jobs = 0, encrypted = 0;
  std::vector<uint8_t> chunk(1 << 20);
  for (size_t k = 0; k < plan.items.size(); ++k) {
    Item& item = plan.items[k];
    Archive* a = item.archive;
    if (item.kind == Kind::Open) {
      a->out_at = Align(pos);
      pos = a->out_at + a->TocEnd();
    } else if (item.kind == Kind::Close) {
      const uint64_t end = Align(pos);
      if (a->parent) {
        Entry e = a->parent->Get(a->parent_index);
        const uint64_t block = (a->out_at - a->parent->out_at) / kBlock;
        if (block > kMaxBlock || end - a->out_at > UINT32_MAX) Fail(a->name + ": too large");
        e.word = (e.word & ~(kMaxBlock << 40)) | block << 40;
        e.e8 = uint32_t(end - a->out_at);
        a->parent->Set(a->parent_index, e);
      }
      std::vector<uint8_t> toc = a->toc;
      Encrypt(toc.data(), toc.size());
      WriteAt(out, a->out_at, a->header, kHeader);
      WriteAt(out, a->out_at + kHeader, toc.data(), toc.size());
      pos = end;
    } else if (item.kind == Kind::Same) {
      Entry e = a->Get(item.index);
      const Entry first = a->Get(item.same);
      e.word = (e.word & 0xFFFF) | (first.word & ~uint64_t(0xFFFF));
      e.e12 = first.e12;
      a->Set(item.index, e);
    } else {
      if (item.kind == Kind::Pack) {
        std::unique_lock lock(m);
        cv.wait(lock, [&] { return item.ready; });
      }
      pos = Align(pos);
      const uint64_t block = (pos - a->out_at) / kBlock;
      if (block > kMaxBlock) Fail(a->name + ": too large");
      Entry e = a->Get(item.index);
      e.word = (e.word & ~(kMaxBlock << 40)) | block << 40;
      if (item.kind == Kind::Pack && item.packed) {
        e.word = (e.word & ~(uint64_t(0xFFFFFF) << 16)) | uint64_t(item.data.size()) << 16;
        if (!e.Resource()) e.e12 = 0;
        repacked++;
        encrypted += item.encrypted;
      } else if (item.kind == Kind::Pack && item.unreadable) {
        unreadable++;
      } else if (item.kind == Kind::Pack) {
        kept++;
      }
      a->Set(item.index, e);
      if (item.kind == Kind::Pack) {
        WriteAt(out, pos, item.data.data(), item.data.size());
        pos += item.data.size();
        after += item.data.size();
        std::vector<uint8_t>().swap(item.data);
        done_jobs++;
      } else {
        for (uint32_t at = 0; at < item.size;) {
          const uint32_t n = std::min<uint32_t>(uint32_t(chunk.size()), item.size - at);
          ReadAt(in, item.in_at + at, chunk.data(), n);
          WriteAt(out, pos + at, chunk.data(), n);
          at += n;
        }
        pos += item.size;
        after += item.size;
      }
    }
    {
      std::lock_guard lock(m);
      written = k + 1;
    }
    cv.notify_all();
    const auto now = std::chrono::steady_clock::now();
    if (now - last >= std::chrono::seconds(10)) {
      last = now;
      printf("%s: %zu / %zu entries packed, %.0f s\n", base.c_str(), done_jobs, jobs,
             std::chrono::duration<double>(now - started).count());
      fflush(stdout);
    }
  }
  for (auto& t : pool) t.join();
  if (ftruncate(out, off_t(pos)) != 0) Fail("cannot set the size of the new archive");
  close(out);
  close(in);
  printf("%s: %zu entries packed with zstd (%zu encrypted resources), %zu kept as LZX (%zu over 16 MB, %zu not readable), "
         "entries %.1f MB -> %.1f MB, %.0f s\n",
         base.c_str(), repacked, encrypted, kept + unreadable, kept, unreadable, before / 1e6, after / 1e6,
         std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count());
  if (lzx_like_zstd) printf("%s: %zu LZX entries start with the zstd magic\n", base.c_str(), size_t(lzx_like_zstd));
  return lzx_like_zstd ? 1 : 0;
}

bool Unpacked(int fd, Archive& a, uint32_t i, std::vector<uint8_t>& out, bool& zstd) {
  const Entry e = a.Get(i);
  std::vector<uint8_t> stored(StoredSize(fd, a, i));
  ReadAt(fd, a.in_at + e.Block() * kBlock, stored.data(), stored.size());
  if (e.Encrypted()) Decrypt(stored.data(), stored.size());
  if (!e.Packed() || e.Packed() == kBig) {
    out = std::move(stored);
    return true;
  }
  const uint32_t skip = e.Resource() ? kHeader : 0;
  if (stored.size() < skip) return false;
  bool unpacked = Unpack(stored.data() + skip, stored.size() - skip, out);
  if (!unpacked && e.Resource()) {
    Decrypt(stored.data(), stored.size());
    unpacked = Unpack(stored.data() + skip, stored.size() - skip, out);
  }
  if (!unpacked) {
    out.resize(stored.size());
    ReadAt(fd, a.in_at + e.Block() * kBlock, out.data(), out.size());
    return true;
  }
  zstd = IsZstd(stored.data() + skip, stored.size() - skip);
  out.insert(out.begin(), stored.begin(), stored.begin() + skip);
  return true;
}

int Verify(const char* a_path, const char* b_path, unsigned threads) {
  const int fa = open(a_path, O_RDONLY), fb = open(b_path, O_RDONLY);
  if (fa < 0 || fb < 0) Fail("cannot open the archives");
  std::vector<std::unique_ptr<Archive>> archives;
  std::vector<std::tuple<Archive*, Archive*, uint32_t>> pairs;
  std::function<void(Archive*, Archive*)> walk = [&](Archive* a, Archive* b) {
    if (a->count != b->count || a->names != b->names) Fail(a->name + ": the tables differ");
    for (uint32_t i = 0; i < a->count; ++i) {
      if (a->IsDirectory(i) != b->IsDirectory(i) || a->Name(i) != b->Name(i)) Fail(a->name + ": the tables differ");
      if (a->IsDirectory(i)) {
        if (memcmp(a->Raw(i), b->Raw(i), 16) != 0) Fail(a->name + a->Name(i) + ": the directories differ");
        continue;
      }
      const Entry ea = a->Get(i), eb = b->Get(i);
      if (ea.Resource() != eb.Resource() || (ea.Resource() && (ea.e8 != eb.e8 || ea.e12 != eb.e12)) ||
          (!ea.Resource() && !NestedArchive(*a, i) && ea.e8 != eb.e8) || (ea.word & 0xFFFF) != (eb.word & 0xFFFF))
        Fail(a->name + a->Name(i) + ": the entries differ");
      if (NestedArchive(*a, i)) {
        if (!NestedArchive(*b, i)) Fail(a->name + a->Name(i) + ": not an archive in the new file");
        archives.push_back(OpenArchive(fa, a->in_at + ea.Block() * kBlock, a, i, a->name + a->Name(i) + "/"));
        Archive* na = archives.back().get();
        archives.push_back(OpenArchive(fb, b->in_at + eb.Block() * kBlock, b, i, b->name + b->Name(i) + "/"));
        walk(na, archives.back().get());
        continue;
      }
      pairs.emplace_back(a, b, i);
    }
  };
  std::string base = a_path;
  base = base.substr(base.find_last_of('/') + 1);
  archives.push_back(OpenArchive(fa, 0, nullptr, 0, base + "/"));
  Archive* ra = archives.back().get();
  archives.push_back(OpenArchive(fb, 0, nullptr, 0, base + "/"));
  walk(ra, archives.back().get());
  std::atomic<size_t> next{0}, bad{0}, zstd{0};
  std::atomic<uint64_t> bytes{0};
  std::vector<std::thread> pool;
  for (unsigned t = 0; t < threads; ++t)
    pool.emplace_back([&] {
      std::vector<uint8_t> da, db;
      for (size_t k; (k = next.fetch_add(1)) < pairs.size();) {
        auto [a, b, i] = pairs[k];
        bool za = false, zb = false;
        const bool ok = Unpacked(fa, *a, i, da, za) && Unpacked(fb, *b, i, db, zb);
        zstd += zb;
        if (!ok || za || da != db) {
          bad++;
          fprintf(stderr, "differs: %s%s\n", a->name.c_str(), a->Name(i).c_str());
        }
        bytes += da.size();
      }
    });
  for (auto& t : pool) t.join();
  close(fa);
  close(fb);
  printf("%s: %zu entries compared (%zu in zstd), %.1f MB unpacked, %zu differ\n", base.c_str(), pairs.size(),
         size_t(zstd), bytes / 1e6, size_t(bad));
  return bad ? 1 : 0;
}

}

int main(int argc, char** argv) {
  unsigned threads = std::max(1u, std::thread::hardware_concurrency());
  bool verify = false;
  std::vector<const char*> args;
  for (int i = 1; i < argc; ++i) {
    if (!strcmp(argv[i], "-j") && i + 1 < argc) {
      threads = unsigned(std::max(1, atoi(argv[++i])));
    } else if (!strcmp(argv[i], "--verify")) {
      verify = true;
    } else {
      args.push_back(argv[i]);
    }
  }
  if (args.size() != 3) {
    fprintf(stderr,
            "usage: gtav_repack [-j threads] <renut_image.bin> <archive.rpf> <new archive.rpf>\n"
            "       gtav_repack [-j threads] --verify <renut_image.bin> <archive.rpf> <new archive.rpf>\n");
    return 2;
  }
  uint8_t key[32] = {};
  if (!KeyFromImage(ReadAll(args[0]), key)) Fail(std::string(args[0]) + " is not GTA V's TU 27 image");
  g_rounds = rijndaelKeySetupDec(g_dec, key, 256);
  rijndaelKeySetupEnc(g_enc, key, 256);
  return verify ? Verify(args[1], args[2], threads) : Repack(args[1], args[2], threads);
}
