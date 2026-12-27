#include "seal.h"

#include <rex/platform.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <random>

#if REX_PLATFORM_SWITCH
extern "C" {
#include <switch/kernel/random.h>
}
#endif

namespace gtav::online::seal {
namespace {

using Words = std::array<uint32_t, 16>;

constexpr std::array<uint32_t, 64> kRounds = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
constexpr size_t kHashBlock = 64;

uint32_t Little(const uint8_t* p) { return p[0] | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

void PutLittle(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (8 * i));
}

uint32_t Big(const uint8_t* p) { return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3]; }

void PutBig(uint8_t* p, uint32_t v) {
  for (int i = 0; i < 4; ++i) p[i] = uint8_t(v >> (24 - 8 * i));
}

void HashBlock(std::array<uint32_t, 8>& state, const uint8_t* block) {
  std::array<uint32_t, 64> w;
  for (size_t i = 0; i < 16; ++i) w[i] = Big(block + 4 * i);
  for (size_t i = 16; i < 64; ++i) {
    const uint32_t s0 = std::rotr(w[i - 15], 7) ^ std::rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    const uint32_t s1 = std::rotr(w[i - 2], 17) ^ std::rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  auto [a, b, c, d, e, f, g, h] = state;
  for (size_t i = 0; i < 64; ++i) {
    const uint32_t one = h + (std::rotr(e, 6) ^ std::rotr(e, 11) ^ std::rotr(e, 25)) + ((e & f) ^ (~e & g)) +
                         kRounds[i] + w[i];
    const uint32_t two = (std::rotr(a, 2) ^ std::rotr(a, 13) ^ std::rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
    h = g, g = f, f = e, e = d + one, d = c, c = b, b = a, a = one + two;
  }
  const std::array<uint32_t, 8> add = {a, b, c, d, e, f, g, h};
  for (size_t i = 0; i < 8; ++i) state[i] += add[i];
}

Bytes Pbkdf2(View password, View salt, size_t size) {
  Bytes out;
  for (uint32_t part = 1; out.size() < size; ++part) {
    Bytes data(salt.begin(), salt.end());
    data.resize(data.size() + 4);
    PutBig(data.data() + data.size() - 4, part);
    const Key hash = Hmac(password, data);
    out.insert(out.end(), hash.begin(), hash.end());
  }
  out.resize(size);
  return out;
}

void Salsa8(Words& x) {
  const Words in = x;
  const auto step = [&](int to, int a, int b, int turn) { x[size_t(to)] ^= std::rotl(x[size_t(a)] + x[size_t(b)], turn); };
  for (int round = 0; round < 4; ++round) {
    for (int i = 0; i < 4; ++i) {
      const int a = 5 * i, b = (a + 4) % 16, c = (a + 8) % 16, d = (a + 12) % 16;
      step(b, a, d, 7), step(c, b, a, 9), step(d, c, b, 13), step(a, d, c, 18);
    }
    for (int i = 0; i < 4; ++i) {
      const int row = 4 * i, a = row + i, b = row + (i + 1) % 4, c = row + (i + 2) % 4, d = row + (i + 3) % 4;
      step(b, a, d, 7), step(c, b, a, 9), step(d, c, b, 13), step(a, d, c, 18);
    }
  }
  for (size_t i = 0; i < 16; ++i) x[i] += in[i];
}

void MixBlocks(std::vector<Words>& blocks, std::vector<Words>& spare) {
  Words x = blocks.back();
  for (size_t i = 0; i < blocks.size(); ++i) {
    for (size_t k = 0; k < 16; ++k) x[k] ^= blocks[i][k];
    Salsa8(x);
    spare[i / 2 + (i % 2 ? blocks.size() / 2 : 0)] = x;
  }
  blocks.swap(spare);
}

void ChaChaBlock(const Key& key, uint32_t counter, const Nonce& nonce, uint8_t* out) {
  Words in = {0x61707865, 0x3320646e, 0x79622d32, 0x6b206574};
  for (size_t i = 0; i < 8; ++i) in[4 + i] = Little(key.data() + 4 * i);
  in[12] = counter;
  for (size_t i = 0; i < 3; ++i) in[13 + i] = Little(nonce.data() + 4 * i);
  Words x = in;
  const auto quarter = [&](size_t a, size_t b, size_t c, size_t d) {
    x[a] += x[b], x[d] = std::rotl(x[d] ^ x[a], 16);
    x[c] += x[d], x[b] = std::rotl(x[b] ^ x[c], 12);
    x[a] += x[b], x[d] = std::rotl(x[d] ^ x[a], 8);
    x[c] += x[d], x[b] = std::rotl(x[b] ^ x[c], 7);
  };
  for (int round = 0; round < 10; ++round) {
    for (size_t i = 0; i < 4; ++i) quarter(i, 4 + i, 8 + i, 12 + i);
    for (size_t i = 0; i < 4; ++i) quarter(i, 4 + (i + 1) % 4, 8 + (i + 2) % 4, 12 + (i + 3) % 4);
  }
  for (size_t i = 0; i < 16; ++i) PutLittle(out + 4 * i, x[i] + in[i]);
}

void ChaCha(const Key& key, const Nonce& nonce, uint8_t* data, size_t size) {
  std::array<uint8_t, 64> stream;
  uint32_t counter = 1;
  for (size_t at = 0; at < size; at += stream.size()) {
    ChaChaBlock(key, counter++, nonce, stream.data());
    for (size_t i = 0; i < std::min(stream.size(), size - at); ++i) data[at + i] ^= stream[i];
  }
}

class Poly1305 {
 public:
  explicit Poly1305(const uint8_t* key) {
    r_ = {Little(key) & 0x3ffffff, (Little(key + 3) >> 2) & 0x3ffff03, (Little(key + 6) >> 4) & 0x3ffc0ff,
          (Little(key + 9) >> 6) & 0x3f03fff, (Little(key + 12) >> 8) & 0x00fffff};
    for (size_t i = 0; i < 4; ++i) pad_[i] = Little(key + 16 + 4 * i);
  }

  void AddPadded(View data) {
    for (size_t at = 0; at < data.size(); at += 16) {
      std::array<uint8_t, 16> block{};
      std::memcpy(block.data(), data.data() + at, std::min<size_t>(16, data.size() - at));
      Add(block.data());
    }
  }

  void Add(const uint8_t* block) {
    h_[0] += Little(block) & 0x3ffffff;
    h_[1] += (Little(block + 3) >> 2) & 0x3ffffff;
    h_[2] += (Little(block + 6) >> 4) & 0x3ffffff;
    h_[3] += Little(block + 9) >> 6;
    h_[4] += Little(block + 12) >> 8 | 1u << 24;
    std::array<uint64_t, 5> d{};
    for (size_t i = 0; i < 5; ++i)
      for (size_t k = 0; k < 5; ++k)
        d[i] += uint64_t(h_[k]) * (k <= i ? r_[i - k] : 5 * r_[5 + i - k]);
    uint64_t carry = 0;
    for (size_t i = 0; i < 5; ++i) {
      d[i] += carry;
      carry = d[i] >> 26;
      h_[i] = uint32_t(d[i]) & 0x3ffffff;
    }
    h_[0] += uint32_t(carry * 5);
    h_[1] += h_[0] >> 26;
    h_[0] &= 0x3ffffff;
  }

  std::array<uint8_t, kTagBytes> Finish() {
    for (int pass = 0; pass < 2; ++pass) {
      uint32_t carry = 0;
      for (uint32_t& limb : h_) {
        limb += carry;
        carry = limb >> 26;
        limb &= 0x3ffffff;
      }
      h_[0] += carry * 5;
    }
    std::array<uint32_t, 5> less = h_;
    uint32_t carry = 5;
    for (uint32_t& limb : less) {
      limb += carry;
      carry = limb >> 26;
      limb &= 0x3ffffff;
    }
    const uint32_t take = 0u - carry;
    for (size_t i = 0; i < 5; ++i) h_[i] = (h_[i] & ~take) | (less[i] & take);
    const std::array<uint32_t, 4> words = {h_[0] | h_[1] << 26, h_[1] >> 6 | h_[2] << 20, h_[2] >> 12 | h_[3] << 14,
                                           h_[3] >> 18 | h_[4] << 8};
    std::array<uint8_t, kTagBytes> tag;
    uint64_t sum = 0;
    for (size_t i = 0; i < 4; ++i) {
      sum += uint64_t(words[i]) + pad_[i];
      PutLittle(tag.data() + 4 * i, uint32_t(sum));
      sum >>= 32;
    }
    return tag;
  }

 private:
  std::array<uint32_t, 5> r_{}, h_{};
  std::array<uint32_t, 4> pad_{};
};

std::array<uint8_t, kTagBytes> Tag(const Key& key, const Nonce& nonce, View open_part, View sealed) {
  std::array<uint8_t, 64> first;
  ChaChaBlock(key, 0, nonce, first.data());
  Poly1305 poly(first.data());
  poly.AddPadded(open_part);
  poly.AddPadded(sealed);
  std::array<uint8_t, 16> sizes{};
  PutLittle(sizes.data(), uint32_t(open_part.size()));
  PutLittle(sizes.data() + 8, uint32_t(sealed.size()));
  poly.Add(sizes.data());
  return poly.Finish();
}

}  // namespace

Key Sha256(View data) {
  std::array<uint32_t, 8> state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                   0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  const size_t whole = data.size() / kHashBlock * kHashBlock;
  for (size_t at = 0; at < whole; at += kHashBlock) HashBlock(state, data.data() + at);
  Bytes last(data.begin() + ptrdiff_t(whole), data.end());
  last.push_back(0x80);
  last.resize((last.size() + 8 + kHashBlock - 1) / kHashBlock * kHashBlock);
  PutBig(last.data() + last.size() - 8, uint32_t(uint64_t(data.size()) >> 29));
  PutBig(last.data() + last.size() - 4, uint32_t(data.size() << 3));
  for (size_t at = 0; at < last.size(); at += kHashBlock) HashBlock(state, last.data() + at);
  Key out;
  for (size_t i = 0; i < 8; ++i) PutBig(out.data() + 4 * i, state[i]);
  return out;
}

Key Hmac(View key, View data) {
  std::array<uint8_t, kHashBlock> block{};
  if (key.size() > block.size()) {
    const Key hash = Sha256(key);
    std::copy(hash.begin(), hash.end(), block.begin());
  } else {
    std::copy(key.begin(), key.end(), block.begin());
  }
  Bytes inner, outer;
  for (const uint8_t byte : block) {
    inner.push_back(byte ^ 0x36);
    outer.push_back(byte ^ 0x5c);
  }
  inner.insert(inner.end(), data.begin(), data.end());
  const Key hash = Sha256(inner);
  outer.insert(outer.end(), hash.begin(), hash.end());
  return Sha256(outer);
}

Bytes Scrypt(View password, View salt, uint32_t cost, uint32_t block, size_t size) {
  Bytes bytes = Pbkdf2(password, salt, 128 * block);
  std::vector<Words> x(2 * block), spare(2 * block), memory(size_t(cost) * 2 * block);
  for (size_t i = 0; i < x.size(); ++i)
    for (size_t k = 0; k < 16; ++k) x[i][k] = Little(bytes.data() + 64 * i + 4 * k);
  for (uint32_t i = 0; i < cost; ++i) {
    std::copy(x.begin(), x.end(), memory.begin() + ptrdiff_t(i * x.size()));
    MixBlocks(x, spare);
  }
  for (uint32_t i = 0; i < cost; ++i) {
    const size_t from = size_t(x.back()[0] & (cost - 1)) * x.size();
    for (size_t b = 0; b < x.size(); ++b)
      for (size_t k = 0; k < 16; ++k) x[b][k] ^= memory[from + b][k];
    MixBlocks(x, spare);
  }
  for (size_t i = 0; i < x.size(); ++i)
    for (size_t k = 0; k < 16; ++k) PutLittle(bytes.data() + 64 * i + 4 * k, x[i][k]);
  return Pbkdf2(password, bytes, size);
}

Key Derive(const Key& root, std::string_view what, View context) {
  Bytes data(what.begin(), what.end());
  data.push_back(0);
  data.insert(data.end(), context.begin(), context.end());
  return Hmac(root, data);
}

Bytes Close(const Key& key, const Nonce& nonce, View open_part, View plain) {
  Bytes out(plain.begin(), plain.end());
  ChaCha(key, nonce, out.data(), out.size());
  const auto tag = Tag(key, nonce, open_part, out);
  out.insert(out.end(), tag.begin(), tag.end());
  return out;
}

std::optional<Bytes> Open(const Key& key, const Nonce& nonce, View open_part, View sealed) {
  if (sealed.size() < kTagBytes) return std::nullopt;
  const View body = sealed.first(sealed.size() - kTagBytes), given = sealed.last(kTagBytes);
  const auto tag = Tag(key, nonce, open_part, body);
  uint8_t differ = 0;
  for (size_t i = 0; i < kTagBytes; ++i) differ |= tag[i] ^ given[i];
  if (differ) return std::nullopt;
  Bytes out(body.begin(), body.end());
  ChaCha(key, nonce, out.data(), out.size());
  return out;
}

void Random(std::span<uint8_t> out) {
#if REX_PLATFORM_SWITCH
  randomGet(out.data(), out.size());
#else
  std::random_device random;
  for (uint8_t& byte : out) byte = uint8_t(random());
#endif
}

bool RandomIsReal() {
  std::array<uint8_t, 32> once, again, constant;
  Random(once);
  Random(again);
  std::mt19937 fixed;
  for (uint8_t& byte : constant) byte = uint8_t(fixed());
  return once != again && once != constant && again != constant;
}

}  // namespace gtav::online::seal
