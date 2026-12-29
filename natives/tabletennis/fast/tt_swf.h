// The Flash player's script values, names and objects (shared by n_82400190.h and n_824039B8.h).
//
// A value is 8 bytes, {bits, type}: 0 text in pooled pieces, 1 a C string, 2 a bool (its first byte), 3 an int, 4 a float, 5 an object,
// 6 a native function, 7 undefined. A script object (virtual table 0x82075134) is 16 bytes: +0 table, +4 first and +8 last
// member, +12 its prototype. A member is 20 bytes: +0 name, +4 value, +12 next, +16 the name's hash; a name is found by its hash alone.
//
// The hash is the ELF one over the upper-case letters, h = h * 16 + c with the top four bits folded back in after each. The original
// takes the string a byte at a time, once for every list it looks in. Here a name is one 8-byte load for as long as it has fewer than
// eight letters (most have one to seven): its length, the upper case and the sum of c * 16^k are three pairwise steps on the
// whole word, and only the seventh letter can need the fold.
#pragma once
#include <bit>

REX_EXTERN(sub_823FE938);

namespace tt::native::swf {

enum Type : uint32_t { kPooled = 0, kText = 1, kBool = 2, kInt = 3, kFloat = 4, kObject = 5, kNative = 6, kUndefined = 7 };

constexpr uint32_t kObjectTable = 0x82075134u;
constexpr uint32_t kTextBuffer = 0x82614C30u;    // 1024 bytes: where a name that is not a C string is printed
constexpr uint32_t kObjectPool = 0x82615040u;    // -> the pool: +6 u16 free, +12 the first free one
constexpr uint32_t kMemberPool = 0x82615034u;    // the same for members
constexpr uint32_t kClasses = 0x82612BF8u;       // -> the list of the built-in classes
constexpr uint32_t kGlobalObject = 0x82612C0Cu;  // _global
constexpr uint32_t kRootSprite = 0x82612C08u;    // _root

constexpr uint64_t kOnes = 0x0101010101010101ull, kTops = 0x8080808080808080ull;

// The store card of a page of the program image: card() leaves those out (the renderer never watches them), the bench asks for them.
TT_INLINE void mark(uint8_t* base, uint32_t ea, uint32_t n) {
  if (base[ea >> 12] | base[(ea + n - 1) >> 12]) [[unlikely]] rex::memory::MarkStoreCardsAt(base, ea, n);
}

TT_INLINE uint64_t raw64(const uint8_t* p) {
  uint64_t v;
  std::memcpy(&v, p, 8);
  return v;
}
TT_INLINE void put64(uint8_t* p, uint64_t v) { std::memcpy(p, &v, 8); }
// A value as it lies in memory.
TT_INLINE uint64_t Value(uint32_t bits, uint32_t type) { return uint64_t(__builtin_bswap32(bits)) | uint64_t(__builtin_bswap32(type)) << 32; }
TT_INLINE uint32_t BitsOf(uint64_t value) { return __builtin_bswap32(uint32_t(value)); }
TT_INLINE uint32_t TypeOf(uint64_t value) { return __builtin_bswap32(uint32_t(value >> 32)); }

// A C string's first eight bytes, the ones after its end cleared.
struct Name {
  const uint8_t* p;
  uint64_t head;
  uint32_t length;  // 8: eight or more
};

constexpr uint64_t Letters(const char* s) {
  uint64_t v = 0;
  for (int i = 0; i < 8 && s[i]; ++i) v |= uint64_t(uint8_t(s[i])) << (8 * i);
  return v;
}

[[gnu::noinline, gnu::cold]] inline uint64_t HeadAtPageEnd(const uint8_t* p) {
  uint64_t v = 0;
  for (int i = 0; i < 8 && p[i]; ++i) v |= uint64_t(p[i]) << (8 * i);
  return v;
}

TT_INLINE Name Read(uint8_t* base, uint32_t ea) {
  Name n{at(base, ea)};
  const uint64_t w = (ea & 0xFFFu) <= 0xFF8u ? raw64(n.p) : HeadAtPageEnd(n.p);
  const uint64_t ends = (w - kOnes) & ~w & kTops;  // the lowest bit set is the first zero byte's
  if (ends != 0) [[likely]] {
    n.head = w & ((ends ^ (ends - 1)) >> 8);
    n.length = uint32_t(std::countr_zero(ends)) >> 3;
  } else {
    n.head = w, n.length = 8;
  }
  return n;
}

// The rest of a name of eight letters or more is `rest`.
TT_INLINE bool Ends(const Name& n, const char* rest) {
  const uint8_t* p = n.p + 8;
  while (*p == uint8_t(*rest)) {
    if (*p == 0) return true;
    ++p, ++rest;
  }
  return false;
}

TT_INLINE uint32_t Fold(uint32_t h) { return (h & 0x0FFFFFFFu) ^ (h >> 28 << 4); }

// The hash of a name from its letter `h_letters` on.
[[gnu::noinline]] inline uint32_t HashOn(const uint8_t* p, uint32_t h) {
  for (uint32_t c; (c = *p) != 0; ++p) {
    if (c - 'a' <= 'z' - 'a') c -= 32;
    h = Fold((h << 4) + uint32_t(int32_t(int8_t(c))));
  }
  return h;
}

TT_INLINE uint32_t Hash(const Name& n) {
  if (n.head < 0x80) return uint32_t(n.head) - (uint32_t(n.head) - 'a' <= 'z' - 'a' ? 32 : 0);  // "f", "i": the scripts' favourites
  if (n.head & kTops) [[unlikely]] return HashOn(n.p, 0);
  const uint32_t length = n.length - (n.length >> 3);  // 7 at most
  uint64_t w = n.head;
  w -= ((w + (0x80 - 'a') * kOnes) & ~(w + (0x7F - 'z') * kOnes) & kTops) >> 2;  // upper case
  w <<= 64 - 8 * length;                                                         // the last letter on top
  w = ((w & 0x00FF00FF00FF00FFull) << 4) + (w >> 8 & 0x00FF00FF00FF00FFull);
  w = ((w & 0x0000FFFF0000FFFFull) << 8) + (w >> 16 & 0x0000FFFF0000FFFFull);
  const uint32_t h = Fold((uint32_t(w) << 16) + uint32_t(w >> 32));
  return n.length < 8 ? h : HashOn(n.p + 7, h);
}

// The value of the member with that hash in the list from `member` on, or null. `hash` is as it lies in memory.
// Most members lie one after the other, 20 bytes apart, as the pool gave them out (407 of the 438 links of _global's list, which every
// unknown name walks to its end). So the next one is not waited for: the walk goes on 20 bytes further and the link, when it
// arrives, only has to confirm it. That is a predicted branch where a chain of loads was (six cycles a link, and a whole cache
// miss for every third one). The empty asm keeps the compiler from putting the link itself back in.
TT_INLINE uint8_t* Find(uint8_t* base, uint32_t member, uint32_t hash) {
  while (member != 0) {
    uint8_t* p = at(base, member);
    for (;;) {
      prefetch(p + 256);                    // _global's list is 9 KB
      const uint64_t link = raw64(p + 12);  // the next one, and this one's hash above it
      if (uint32_t(link >> 32) == hash) return p + 4;
      const uint32_t next = __builtin_bswap32(uint32_t(link));
      member += 20, p += 20;
      if (next != member) {
        member = next;
        break;
      }
      __asm__("" : "+r"(member));
    }
  }
  return nullptr;
}

// A script object's member: its own, else a built-in class, else one of _global's.
TT_INLINE uint8_t* FindMember(uint8_t* base, const uint8_t* object, const Name& name) {
  const uint32_t hash = __builtin_bswap32(Hash(name));
  if (uint8_t* const own = Find(base, ld32(object + 4), hash)) return own;
  if (uint8_t* const built_in = Find(base, ld32(at(base, ld32(at(base, kClasses)))), hash)) return built_in;
  return Find(base, ld32(at(base, ld32(at(base, kGlobalObject)) + 4)), hash);
}

// Takes one off a pool's free list (0: none left, counted all the same).
TT_INLINE uint32_t Take(uint8_t* base, uint32_t pool_at) {
  const uint32_t pool = ld32(at(base, pool_at));
  uint8_t* const p = at(base, pool);
  const uint32_t one = ld32(p + 12);
  st16(p + 6, uint16_t(ld16(p + 6) - 1));
  st32(p + 12, ld32(at(base, one)));
  card(base, pool + 6, 10);
  return one;
}

// A new object without members.
inline uint32_t NewObject(uint8_t* base) {
  const uint32_t object = Take(base, kObjectPool);
  if (object != 0) {
    uint8_t* const p = at(base, object);
    st32(p, kObjectTable), st32(p + 4, 0), st32(p + 8, 0), st32(p + 12, 0);
    card(base, object, 16);
  }
  return object;
}

// sub_823FE938: a value of any type printed as a C string, in `buffer` if it is not one already. 0 for objects and undefined.
[[gnu::noinline, gnu::cold]] inline uint32_t Print(PPCContext& ctx, uint8_t* base, uint32_t value, uint32_t buffer, uint32_t size,
                                                   uint32_t stack) {
  const uint32_t sp = ctx.r1.u32;
  ctx.r1.u32 = stack;
  ctx.r3.u64 = value, ctx.r4.u64 = buffer, ctx.r5.u64 = size;
  sub_823FE938(ctx, base);
  ctx.r1.u32 = sp;
  return ctx.r3.u32;
}

// object.prototype, made when it is first asked for.
[[gnu::noinline, gnu::cold]] inline uint64_t Prototype(uint8_t* base, uint32_t object) {
  uint8_t* const p = at(base, object);
  if (ld32(p + 12) == 0) {
    const uint32_t made = NewObject(base);
    st32(p + 12, made);
    card(base, object + 12, 4);
  }
  return Value(ld32(p + 12), kObject);
}

// object[name], virtual 40 of a script object. False: no such member.
TT_INLINE bool Get(uint8_t* base, uint32_t object, const Name& name, uint64_t& value) {
  if (const uint32_t first = uint8_t(name.head); (first & 0xFBu) == 'p') {  // p or t
    if (name.head == Letters("this")) return value = Value(object, kObject), true;
    if (name.head == Letters("prototype") && Ends(name, "e")) [[unlikely]] return value = Prototype(base, object), true;
  }
  const uint8_t* const found = FindMember(base, at(base, object), name);
  if (found == nullptr) return false;
  value = raw64(found);
  return true;
}

}  // namespace tt::native::swf
