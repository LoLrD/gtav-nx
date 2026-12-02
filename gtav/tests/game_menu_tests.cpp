#include "menu/rpf.h"

#include "crypto/rijndael-alg-fst.h"

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#define CHECK(condition)                                                          \
  do {                                                                            \
    if (!(condition)) {                                                           \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #condition);   \
      std::abort();                                                               \
    }                                                                             \
  } while (0)

namespace {

void PutBe32(std::vector<uint8_t>& out, uint32_t v) {
  out.push_back(uint8_t(v >> 24));
  out.push_back(uint8_t(v >> 16));
  out.push_back(uint8_t(v >> 8));
  out.push_back(uint8_t(v));
}

void PutBe64(std::vector<uint8_t>& out, uint64_t v) {
  PutBe32(out, uint32_t(v >> 32));
  PutBe32(out, uint32_t(v));
}

std::array<uint8_t, 32> Key(uint8_t first) {
  std::array<uint8_t, 32> key{};
  for (size_t i = 0; i < key.size(); ++i) key[i] = uint8_t(first + i);
  return key;
}

std::filesystem::path WritePlainRpf(const std::string& text) {
  std::vector<uint8_t> toc;
  PutBe32(toc, 0x7FFFFF00);
  PutBe32(toc, 0);
  PutBe32(toc, 1);
  PutBe32(toc, 1);
  const uint64_t blocks = 1;
  PutBe64(toc, (blocks << 40) | 1);
  PutBe32(toc, uint32_t(text.size()));
  PutBe32(toc, 0);
  const char names[] = "\0x.xml\0\0\0\0\0\0\0\0\0";
  toc.insert(toc.end(), names, names + 16);
  const auto key = Key(0x00);
  uint32_t rk[60];
  const int rounds = rijndaelKeySetupEnc(rk, key.data(), 256);
  for (size_t i = 0; i < toc.size(); i += 16) rijndaelEncrypt(rk, rounds, &toc[i], &toc[i]);
  std::vector<uint8_t> file;
  file.insert(file.end(), {'R', 'P', 'F', '7'});
  PutBe32(file, 2);
  PutBe32(file, 16);
  PutBe32(file, 0x0FFFFFF7);
  file.insert(file.end(), toc.begin(), toc.end());
  file.resize(512 * blocks, 0);
  file.insert(file.end(), text.begin(), text.end());
  const auto path = std::filesystem::temp_directory_path() / "gtav_menu_test.rpf";
  std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
  return path;
}

void test_strip_xmem_chunks() {
  const std::vector<uint8_t> chunks = {0xFF, 0x00, 0x10, 0x00, 0x03, 'a', 'b', 'c', 0x00, 0x02, 'd', 'e'};
  const std::vector<uint8_t> raw = gtav::menu::StripXMemChunks(chunks);
  CHECK(std::string(raw.begin(), raw.end()) == "abcde");
}

void test_read_rpf_plain() {
  const std::string text = "<?xml version=\"1.0\"?><CMenuArray/>";
  const auto path = WritePlainRpf(text);
  const auto key = Key(0x00);
  const auto found = gtav::menu::ReadRpfFile(path, "x.xml", key);
  CHECK(found && *found == text);
  CHECK(!gtav::menu::ReadRpfFile(path, "y.xml", key));
  CHECK(!gtav::menu::ReadRpfFile(path, "x.xml", Key(0xFF)));
  std::filesystem::remove(path);
}

}  // namespace

int main() {
  test_strip_xmem_chunks();
  test_read_rpf_plain();
  std::puts("ok");
  return 0;
}
