// sub_824039B8 - the Flash player's script interpreter (ActionScript 1/2 byte code): r3 = the code, r4 = the sprite it runs for,
// r5 = the script, r6 = its length in bytes (0: to the end mark), r7 = 256 registers or 0 for its own, r8 = 0 to start with an empty
// value stack. Returns r3 = where it stopped. The HUD's and the menus' frame scripts run through it, nested when they call functions.
//
// An operation is a byte, from 0x80 on with a 16-bit length and data. Values (tt_swf.h) pass through one stack of the program, 8
// bytes each at 0x82726078, its depth at 0x826150FC; names are strings of the script's constant pool, whose addresses operation
// 0x88 writes to 0x82615100. All of that is seen by others and ends as the original leaves it, values popped long ago included.
//
// Where the original's time goes, and what is done instead:
//   - It sets up 256 registers in its frame on every call: here only a script that uses one pays for them.
//   - The depth is loaded and stored around each step: here the top of the stack is a host pointer in a register, written back
//     for the calls that may run other scripts, and at the end. Values move as one 8-byte load and store.
//   - Every variable or member goes through a virtual call that prints the name (a copy of a pointer), compares it byte by byte
//     with up to sixteen special names in turn, hashes it, and may do all that again for the sprite's member object. Here the
//     name is one 64-bit word; a name without '_', 't' or 'o' in front is none of the special ones, the others are told apart by the
//     second letter, and the hash is made once. Sprites and script objects are known by their tables; other classes, and the
//     few properties that need real work (_width, _rotation, text), get the virtual call.
//   - The constant pool is split 16 bytes at a time, one step a name.
//   - Nothing is done for the original's traces: they are an empty function.
//
// Operations the recorded scripts do not lean on (the string functions, literals of arrays and objects, function definitions, URLs),
// an operation on too few values, and arithmetic on a string are given to the original one at a time: its own length argument makes
// it run exactly one operation. That is why a call with length 1 is left to it.
//
// Two oddities of the original are kept because scripts see them: a pushed float's four bytes are read again as the next items, and
// a variable that does not exist is made, with the value 0, by reading it.
//
// A bool is one byte of the value; the original leaves in the other three what its frame held there. boolean() takes them from the
// same place.
//
// Cortex-A57 (tools/native_bench/cycles.py: llvm-mca on the instructions a recorded call executes), the copy against this:
// the mean of four scripts 18,792 cycles against 4,317 (23 %), of another session 23,167 against 7,839 (34 %).
#pragma once
#include "cpu/hot/natives/tt_swf.h"

REX_EXTERN(sub_824039B8);
REX_EXTERN(sub_823FED90);
REX_EXTERN(sub_82407260);

namespace tt::native {

namespace script_824039B8 {
using namespace swf;

constexpr uint32_t kDepth = 0x826150FCu, kStack = 0x82726078u;
constexpr uint32_t kPool = 0x82615100u, kPoolCount = 0x82616AB8u;
constexpr uint32_t kSpriteTable = 0x820754C4u;
constexpr uint32_t kNothing = 0x8245A890u;            // a virtual function that only returns 0
constexpr uint32_t kSpecialNames = 0x826150C8u;       // the hashes of 13 names whose members go to the front of a list
constexpr uint32_t kSpecialNamesReady = 0x82616A82u;  // byte: they have been computed
constexpr uint32_t kArrayPool = 0x82615038u, kArrayTable = 0x8207577Cu;
constexpr uint32_t kErrorText = 0x820755A4u;          // "#ERROR#", the result of a division by zero
constexpr uint32_t kFrame = 12048;                    // the original's frame; its callees get their stack below it

constexpr uint64_t Tag(uint32_t type) { return uint64_t(__builtin_bswap32(type)) << 32; }
constexpr uint64_t kZero = Tag(kInt), kNone = Tag(kUndefined);

TT_INLINE uint32_t raw32(const uint8_t* p) {
  uint32_t v;
  std::memcpy(&v, p, 4);
  return v;
}
TT_INLINE uint32_t le16(const uint8_t* p) {
  uint16_t v;
  std::memcpy(&v, p, 2);
  return v;
}

// ---- Values as numbers. Strings are not handled here: Texty() ones go to the original. ----

TT_INLINE bool Texty(uint64_t v) { return int32_t(TypeOf(v)) <= int32_t(kText); }
TT_INLINE bool Whole(uint64_t v) { return TypeOf(v) - kBool <= kInt - kBool; }

TT_INLINE int32_t ToInt(uint64_t v) {
  const uint32_t type = TypeOf(v);
  if (type == kInt) [[likely]] return int32_t(BitsOf(v));
  if (type == kBool) return uint8_t(v);
  if (type != kFloat) return 0;
  const float f = std::bit_cast<float>(BitsOf(v));
  if (!(f > -2147483648.0f)) return INT32_MIN;  // a NaN too
  return f >= 2147483648.0f ? INT32_MAX : int32_t(f);
}
TT_INLINE float ToFloat(uint64_t v) {
  const uint32_t type = TypeOf(v);
  if (type == kFloat) return std::bit_cast<float>(BitsOf(v));
  if (type == kInt) return float(int32_t(BitsOf(v)));
  return type == kBool ? float(uint8_t(v)) : 0.0f;
}
TT_INLINE bool ToBool(uint64_t v) {
  const uint32_t type = TypeOf(v);
  if (type == kBool) [[likely]] return uint8_t(v) != 0;
  if (type == kInt || type == kObject) return uint32_t(v) != 0;
  return type == kFloat && std::bit_cast<float>(BitsOf(v)) != 0.0f;
}
TT_INLINE uint64_t Float(float f) { return Value(std::bit_cast<uint32_t>(f), kFloat); }
TT_INLINE uint64_t Int(uint32_t i) { return Value(i, kInt); }

// strcmp's sign.
TT_INLINE int Order(uint8_t* base, uint32_t a, uint32_t b) {
  const Name x = Read(base, a), y = Read(base, b);
  if (x.head != y.head) return __builtin_bswap64(x.head) < __builtin_bswap64(y.head) ? -1 : 1;
  if (x.length < 8) return 0;
  const uint8_t *p = x.p + 8, *q = y.p + 8;
  while (*p == *q && *p != 0) ++p, ++q;
  return int(*p) - int(*q);
}

// ---- Members ----

enum State : uint64_t { kMissing = 0, kFound = 1, kAsk = 2 };  // kAsk: nothing done, make the virtual call
struct Answer {
  uint64_t value, state;
};

[[gnu::noinline]] inline Answer ReadObject(uint8_t* base, uint32_t object, uint32_t text) {
  uint64_t value = 0;
  const bool found = Get(base, object, Read(base, text), value);
  return {value, found ? kFound : kMissing};
}

// sprite[name], sub_823FFB40.
[[gnu::noinline]] inline Answer ReadSprite(uint8_t* base, uint32_t sprite, uint32_t text) {
  uint8_t* const s = at(base, sprite);
  const Name name = Read(base, text);
  const uint64_t head = name.head;
  const auto property = [s](uint32_t offset, uint32_t type) { return Answer{raw32(s + offset) | Tag(type), kFound}; };
  const uint32_t first = uint8_t(head);
  if (first == '_') {
    switch (uint8_t(head >> 8)) {
      case 'x':
        if (head == Letters("_x")) return property(112, kFloat);
        if (head == Letters("_xscale")) return property(104, kFloat);
        break;
      case 'y':
        if (head == Letters("_y")) return property(116, kFloat);
        if (head == Letters("_yscale")) return property(108, kFloat);
        break;
      case 'p':
        if (head == Letters("_parent")) {
          const uint32_t parent = ld32(s + 176);
          return {Value(parent != 0 ? parent : sprite, kObject), kFound};
        }
        break;
      case 'r':
        if (head == Letters("_root")) return {raw32(at(base, kRootSprite)) | Tag(kObject), kFound};
        if (head == Letters("_rotation") && Ends(name, "n")) return property(84, kFloat);
        break;
      case 'g':
        if (head == Letters("_global")) return {raw32(at(base, kGlobalObject)) | Tag(kObject), kFound};
        break;
      case 'n':
        if (head == Letters("_name")) return property(188, kText);
        break;
      case 'a':
        if (head == Letters("_alpha")) return {Float(float(s[79]) * 100.0f * std::bit_cast<float>(0x3B808081u)), kFound};
        break;
      case 'w':
        if (head == Letters("_width")) return {0, kAsk};
        break;
      case 'h':
        if (head == Letters("_height")) return {0, kAsk};
        break;
    }
  } else if (first == 't') {
    if (head == Letters("this")) return {Value(sprite, kObject), kFound};
    if (head == Letters("textColor") && Ends(name, "r")) return {Int(uint32_t(s[76]) << 16 | uint32_t(s[77]) << 8 | s[78]), kFound};
  } else if (first == 'o') {
    if (head == Letters("onEnterFrame") && Ends(name, "rame")) return property(204, kObject);
  }
  // The symbol is asked first; only some kinds have members of their own.
  if (ld32(at(base, ld32(at(base, ld32(s + 4)))) + 16) != kNothing) [[unlikely]] return {0, kAsk};
  const uint32_t members = ld32(s + 160);
  uint64_t value = 0;
  if (members != 0) [[likely]] {
    if (ld32(at(base, members)) != kObjectTable) [[unlikely]] return {0, kAsk};
    if (Get(base, members, name, value)) return {value, kFound};
  }
  // Not there: the sprite gets a new, empty member object, in the place of the one it had, if any. (So does the original.)
  if (ld32(at(base, ld32(at(base, kObjectPool))) + 12) == 0) [[unlikely]] return {0, kAsk};
  const uint32_t made = NewObject(base);
  st32(s + 160, made);
  card(base, sprite + 160, 4);
  if (members != 0) return {0, kMissing};  // the other two lists have been looked through
  const bool found = Get(base, made, name, value);
  return {value, found ? kFound : kMissing};
}

// Sets a member of the list {first, last} at `list`, sub_823FF428. False: nothing done.
TT_INLINE bool SetMember(uint8_t* base, uint32_t list, uint32_t text, const Name& name, uint64_t value) {
  uint8_t* const l = at(base, list);
  const uint32_t hash = __builtin_bswap32(Hash(name)), first = ld32(l);
  if (uint8_t* const found = Find(base, first, hash)) {
    put64(found, value);
    card(base, uint32_t(found - l) + list, 8);
    return true;
  }
  if (at(base, kSpecialNamesReady)[0] == 0 || ld32(at(base, ld32(at(base, kMemberPool))) + 12) == 0) [[unlikely]] return false;
  const uint32_t member = Take(base, kMemberPool);
  uint8_t* const m = at(base, member);
  st32(m, text);
  put64(m + 4, value);
  st32(m + 12, 0);
  std::memcpy(m + 16, &hash, 4);
  card(base, member, 20);
  card(base, list, 8);
  if (first == 0) {
    st32(l, member), st32(l + 4, member);
    return true;
  }
  const uint8_t* const special = at(base, kSpecialNames);
  uint32_t same = 0;
  for (int i = 0; i < 13; ++i) same |= raw32(special + 4 * i) == hash;
  if (same) {
    st32(m + 12, first), st32(l, member);
  } else {
    const uint32_t last = ld32(l + 4);
    st32(at(base, last) + 12, member);
    card(base, last + 12, 4);
    st32(l + 4, member);
  }
  return true;
}

[[gnu::noinline]] inline bool WriteObject(uint8_t* base, uint32_t object, uint32_t text, uint64_t value) {
  return SetMember(base, object + 4, text, Read(base, text), value);
}

// sprite[name] = value, sub_82400378. False: nothing done, make the virtual call.
[[gnu::noinline]] inline bool WriteSprite(uint8_t* base, uint32_t sprite, uint32_t text, uint64_t value) {
  uint8_t* const s = at(base, sprite);
  const Name name = Read(base, text);
  const uint64_t head = name.head;
  const uint32_t first = uint8_t(head);
  if (first == '_') {
    uint32_t offset = 0;
    if (head == Letters("_x")) offset = 112;
    else if (head == Letters("_y")) offset = 116;
    else if (head == Letters("_xscale")) offset = 104;
    else if (head == Letters("_yscale")) offset = 108;
    if (offset != 0) {
      if (Texty(value)) [[unlikely]] return false;
      stf(s + offset, ToFloat(value));
      s[149] = 1;
      card(base, sprite + offset, 150 - offset);
      return true;
    }
    if (head == Letters("_alpha")) {
      if (Texty(value)) [[unlikely]] return false;
      s[79] = uint8_t(int32_t(uint32_t(ToInt(value)) * 255u) / 100);
      card(base, sprite + 79, 1);
      return true;
    }
    if (head == Letters("_rotation") || head == Letters("_seamFix") || head == Letters("__texturename") ||
        head == Letters("__drawcallback"))
      return false;
  } else if (first == 't') {
    if (head == Letters("text") || head == Letters("textColor")) return false;
  } else if (first == 'o') {
    if (head == Letters("onEnterFrame") || head == Letters("onRelease")) return false;
  }
  if (ld32(at(base, ld32(at(base, ld32(s + 4)))) + 20) != kNothing) [[unlikely]] return false;
  uint32_t members = ld32(s + 160);
  if (members == 0) {
    if (ld32(at(base, ld32(at(base, kObjectPool))) + 12) == 0 || at(base, kSpecialNamesReady)[0] == 0 ||
        ld32(at(base, ld32(at(base, kMemberPool))) + 12) == 0) [[unlikely]]
      return false;
    members = NewObject(base);
    st32(s + 160, members);
    card(base, sprite + 160, 4);
  } else if (ld32(at(base, members)) != kObjectTable) [[unlikely]] {
    return false;
  }
  return SetMember(base, members + 4, text, name, value);
}

// The virtual calls, with the name and the value where the original has them.
[[gnu::noinline, gnu::cold]] inline Answer AskRead(PPCContext& ctx, uint8_t* base, uint32_t object, uint64_t name, uint32_t name_at,
                                                   uint32_t out, uint32_t stack) {
  put64(at(base, name_at), name), put64(at(base, out), kNone);
  ctx.r1.u32 = stack;
  ctx.r3.u64 = object, ctx.r4.u64 = name_at, ctx.r5.u64 = out;
  REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, object))) + 40));
  return {raw64(at(base, out)), ctx.r3.u8 != 0 ? kFound : kMissing};
}
[[gnu::noinline, gnu::cold]] inline void AskWrite(PPCContext& ctx, uint8_t* base, uint32_t object, uint32_t name_at, uint32_t value_at,
                                                  uint32_t stack) {
  ctx.r1.u32 = stack;
  ctx.r3.u64 = object, ctx.r4.u64 = name_at, ctx.r5.u64 = value_at;
  REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, object))) + 44));
}

TT_INLINE bool IsName(uint64_t v) { return TypeOf(v) == kText && uint32_t(v) != 0; }

TT_INLINE Answer Look(uint8_t* base, uint32_t object, uint64_t name) {
  if (!IsName(name)) [[unlikely]] return {0, kAsk};
  const uint32_t table = ld32(at(base, object));
  if (table == kSpriteTable) return ReadSprite(base, object, BitsOf(name));
  if (table == kObjectTable) return ReadObject(base, object, BitsOf(name));
  return {0, kAsk};
}
TT_INLINE bool Put(uint8_t* base, uint32_t object, uint64_t name, uint64_t value) {
  if (!IsName(name)) [[unlikely]] return false;
  const uint32_t table = ld32(at(base, object));
  if (table == kSpriteTable) return WriteSprite(base, object, BitsOf(name), value);
  if (table == kObjectTable) return WriteObject(base, object, BitsOf(name), value);
  return false;
}

// ---- Pieces of single operations ----

// A bit for each zero byte of 16, four apart.
TT_INLINE uint64_t Ends16(const uint8_t* p) {
#if defined(__aarch64__)
  return vget_lane_u64(vreinterpret_u64_u8(vshrn_n_u16(vreinterpretq_u16_u8(vceqzq_u8(vld1q_u8(p))), 4)), 0) & 0x1111111111111111ull;
#else
  uint64_t m = 0;
  for (int i = 0; i < 16; ++i) m |= uint64_t(p[i] == 0) << (4 * i);
  return m;
#endif
}

// Operation 0x88: the addresses of `count` strings, one after the other from p (guest address ea) on.
TT_INLINE void SplitPool(uint8_t* base, const uint8_t* p, uint32_t ea, uint32_t count) {
  st32(at(base, kPoolCount), count);
  mark(base, kPoolCount, 4);
  if (count == 0) return;
  mark(base, kPool, 4 * count);
  uint8_t* out = at(base, kPool);
  uint8_t* const last = out + 4 * size_t(count - 1);
  st32(out, ea);
  uint32_t skip = ea & 15;
  const uint8_t* block = p - skip;
  uint32_t next = ea - skip + 1;  // the address after the block's first byte
  uint64_t ends = Ends16(block) & (~0ull << (4 * skip));
  while (out != last) {
    while (ends == 0) block += 16, next += 16, ends = Ends16(block);
    out += 4;
    st32(out, next + (uint32_t(std::countr_zero(ends)) >> 2));
    ends &= ends - 1;
  }
}

// A double of the byte code (its two words swapped) as the original narrows it: bits cut off, no rounding, no check of the range.
TT_INLINE uint64_t Narrow(uint64_t w) {
  if (w == 0) return kZero;
  const uint64_t d = std::rotr(w, 32);
  const uint32_t high = uint32_t(d >> 32);
  const uint32_t bits = (((high >> 20) + 128) << 23) | (high & 0x80000000u) | (uint32_t(d >> 29) & 0x7FFFFFu);
  return Value(bits, kFloat);
}

// The operation at pc by the original.
[[gnu::noinline, gnu::cold]] inline void Original(PPCContext& ctx, uint8_t* base, uint32_t pc, uint32_t self, uint32_t script,
                                                  uint32_t registers, uint32_t home) {
  ctx.r1.u32 = home;
  ctx.r3.u64 = pc, ctx.r4.u64 = self, ctx.r5.u64 = script, ctx.r6.u64 = 1, ctx.r7.u64 = registers, ctx.r8.u64 = 1;
  sub_824039B8(ctx, base);
}

// What follows an operation given to the original. The two that define functions hold the function's code behind their data; one of
// them has its numbers the other way round from the rest of the byte code.
[[gnu::noinline, gnu::cold]] inline const uint8_t* After(const uint8_t* pc) {
  const uint32_t op = *pc;
  if (op < 0x80) return pc + 1;
  if (op == 0x9A) return pc + 2;
  uint32_t rest = le16(pc + 1);
  const uint8_t* p = pc + 3;
  const auto pass = [&p, &rest] {
    do --rest;
    while (*p++ != 0);
  };
  if (op == 0x8E) {
    pass();
    uint32_t parameters = le16(p);
    p += 5, rest -= 5;
    for (; parameters != 0; --parameters) ++p, --rest, pass();
    const uint32_t code = le16(p);
    p += 2 + code, rest -= 2;
  } else if (op == 0x9B) {
    pass();
    uint32_t parameters = ld16(p);
    p += 2, rest -= 2;
    for (; parameters != 0; --parameters) pass();
    const uint32_t code = ld16(p);
    p += 2 + code, rest -= 2;
  }
  return p + uint16_t(rest);
}

// An empty array: an object with +16 its elements, +20 u16 how many, +22 u16.
inline uint32_t NewArray(uint8_t* base) {
  const uint32_t array = Take(base, kArrayPool);
  uint8_t* const p = at(base, array);
  st32(p, kArrayTable), st32(p + 4, 0), st32(p + 8, 0), st32(p + 12, 0), st32(p + 16, 0), st32(p + 20, 0);
  card(base, array, 24);
  return array;
}

// The 88 arguments a called function can look at.
TT_INLINE void NoArguments(uint8_t* p) {
  for (int i = 0; i < 88; ++i) put64(p + 8 * i, kNone);
}

// b + a as text, sub_823FED90's pooled kind, where one of them is a string. The joined string lies on the guest's stack, which stays
// that much lower until the script ends. (The pool takes it 12 letters a piece: the bytes behind its end in the last piece are what
// lay on that stack before, and not always the original's. Nothing reads them.)
[[gnu::noinline, gnu::cold]] inline uint64_t Join(PPCContext& ctx, uint8_t* base, uint32_t b_at, uint32_t a_at, uint32_t frame,
                                                  uint32_t& low) {
  const auto text = [&](uint32_t slot, uint32_t buffer) {
    const uint64_t v = raw64(at(base, slot));
    return at(base, TypeOf(v) == kText ? BitsOf(v) : Print(ctx, base, slot, buffer, 128, low));
  };
  const char* const a = reinterpret_cast<const char*>(text(a_at, frame + 1504));
  const char* const b = reinterpret_cast<const char*>(text(b_at, frame + 1632));
  const uint32_t la = uint32_t(std::strlen(a)), lb = uint32_t(std::strlen(b));
  low -= (la + lb + 1 + 15) & ~15u;
  uint8_t* const joined = at(base, low + 80);
  std::memmove(joined, b, lb), std::memmove(joined + lb, a, la + 1);
  ctx.r1.u32 = low;
  ctx.r3.u64 = low + 80;
  sub_823FED90(ctx, base);
  return Value(ctx.r3.u32, kPooled);
}

}  // namespace script_824039B8

inline bool n_824039B8(PPCContext& ctx, uint8_t* base) {
  using namespace script_824039B8;
  if (ctx.r6.u32 == 1) [[unlikely]] return false;  // Original() above
  const uint32_t start = ctx.r3.u32, self = ctx.r4.u32, script = ctx.r5.u32, length = ctx.r6.u32, registers = ctx.r7.u32;
  const uint32_t home = ctx.r1.u32, frame = home - kFrame;
  uint32_t low = frame;  // the stack for calls
  const uint8_t* const code = at(base, start);
  const uint8_t* const stop = at(base, start + length);
  const uint8_t* const limit = length != 0 ? stop : reinterpret_cast<const uint8_t*>(~uintptr_t(0));
  uint8_t* const depth = at(base, kDepth);
  uint8_t* const stack = at(base, kStack);
  uint8_t* top = stack;  // where the next value goes
  const auto save = [&] { st32(depth, uint32_t((top - stack) >> 3)); };
  const auto load = [&] { top = stack + 8 * ptrdiff_t(int32_t(ld32(depth))); };
  const auto slot = [&](const uint8_t* p) { return kStack + uint32_t(p - stack); };
  const auto address = [&](const uint8_t* p) { return start + uint32_t(p - code); };
  const auto has = [&](int values) { return top - stack >= 8 * values; };
  const auto boolean = [&](uint32_t offset, bool b) {
    return uint64_t((raw32(at(base, frame + offset)) & 0xFFFFFF00u) | uint32_t(b)) | Tag(kBool);
  };
  // The call of a function: its `count` arguments off the stack into the frame, the result there undefined.
  const auto pass = [&](int32_t count, uint32_t result) {
    uint8_t* const to = at(base, frame + 1760);
    NoArguments(to);
    for (int32_t i = 0; i < count; ++i) top -= 8, put64(to + 8 * size_t(i), raw64(top));
    put64(at(base, frame + result), kNone);
    save();
    ctx.r1.u32 = low;
    ctx.r5.u64 = uint32_t(count), ctx.r6.u64 = frame + 1760;
  };
  if (ctx.r8.u8 != 0) load();
  ctx.fpscr.disableFlushMode();

  uint64_t own[256];  // the registers, when the caller has none; set up by the first use
  uint8_t* bank = registers != 0 ? at(base, registers) : nullptr;
  const auto bank_ready = [&] {
    if (bank == nullptr) {
      for (uint64_t& r : own) r = kNone;
      bank = reinterpret_cast<uint8_t*>(own);
    }
  };

  const uint8_t* pc = code;
  while (*pc != 0 && pc < limit) {
    switch (*pc) {
      case 0x96: {  // push
        const uint8_t* p = pc + 3;
        const uint8_t* end = p + le16(pc + 1);
        do {
          const uint32_t type = *p++;
          uint64_t v;
          if (type == 8) [[likely]] {
            v = raw32(at(base, kPool) + 4 * size_t(*p)) | Tag(kText);
            p += 1;
          } else if (type == 7) {
            v = uint64_t(__builtin_bswap32(raw32(p))) | Tag(kInt);
            p += 4;
          } else if (type == 6) {
            v = Narrow(raw64(p));
            p += 8;
          } else {
            switch (type) {
              case 0:
                v = Value(address(p), kText);
                while (*p++ != 0) {
                }
                break;
              case 1:
                // The original counts the four bytes but does not step over them: it reads them again as the next items.
                v = uint64_t(__builtin_bswap32(raw32(p))) | Tag(kFloat);
                end -= 4;
                break;
              case 2:
              case 3: v = kZero; break;
              case 4:
                bank_ready();
                v = raw64(bank + 8 * size_t(*p));
                p += 1;
                break;
              case 5:
                v = boolean(312, *p != 0);
                p += 1;
                break;
              case 9:
                v = raw32(at(base, kPool) + 4 * size_t(le16(p))) | Tag(kText);
                p += 2;
                break;
              default: continue;
            }
          }
          put64(top, v);
          top += 8;
        } while (uint16_t(end - p) != 0);
        pc = p;
        continue;
      }

      case 0x1C: {  // the variable of that name
        if (!has(1)) goto original;
        const uint64_t name = raw64(top - 8);
        Answer a = Look(base, self, name);
        if (a.state == kAsk) [[unlikely]] {
          top -= 8, save();
          a = AskRead(ctx, base, self, name, frame + 80, frame + 120, low);
          load(), top += 8;
        }
        if (a.state == kMissing) [[unlikely]] {  // made, with the value 0
          a.value = kZero;
          if (!Put(base, self, name, kZero)) {
            put64(at(base, frame + 80), name), put64(at(base, frame + 120), kZero);
            top -= 8, save();
            AskWrite(ctx, base, self, frame + 80, frame + 120, low);
            load(), top += 8;
            a.value = raw64(at(base, frame + 120));
          }
        }
        put64(top - 8, a.value);
        pc += 1;
        continue;
      }

      case 0x4E: {  // object, name: the member
        if (!has(2)) goto original;
        const uint64_t name = raw64(top - 8), object = raw64(top - 16);
        if (TypeOf(object) != kObject) {
          if (Texty(object)) goto original;
          top -= 8;
          put64(top - 8, kZero);
          pc += 1;
          continue;
        }
        Answer a = Look(base, BitsOf(object), name);
        top -= 8;
        if (a.state == kAsk) [[unlikely]] {
          put64(at(base, frame + 80), object);
          top -= 8, save();
          a = AskRead(ctx, base, BitsOf(object), name, frame + 88, frame + 224, low);
          load(), top += 8;
        }
        put64(top - 8, a.state == kMissing ? kZero : a.value);
        pc += 1;
        continue;
      }

      case 0x4F: {  // object, name, value: sets the member
        if (!has(3)) goto original;
        top -= 24;
        const uint64_t object = raw64(top);
        if (TypeOf(object) == kObject && !Put(base, BitsOf(object), raw64(top + 8), raw64(top + 16))) [[unlikely]] {
          save();
          AskWrite(ctx, base, BitsOf(object), slot(top + 8), slot(top + 16), low);
          load();
        }
        pc += 1;
        continue;
      }

      case 0x1D:    // name, value: sets the variable
      case 0x3C: {  // the same for a local one
        if (!has(2)) goto original;
        top -= 16;
        if (!Put(base, self, raw64(top), raw64(top + 8))) [[unlikely]] {
          save();
          AskWrite(ctx, base, self, slot(top), slot(top + 8), low);
          load();
        }
        pc += 1;
        continue;
      }
      case 0x41: {  // a local variable without a value
        if (!has(1)) goto original;
        top -= 8;
        if (!Put(base, self, raw64(top), Tag(kObject))) [[unlikely]] {
          put64(at(base, frame + 480), Tag(kObject));
          save();
          AskWrite(ctx, base, self, slot(top), frame + 480, low);
          load();
        }
        pc += 1;
        continue;
      }

      case 0x9D: {  // if: jumps
        if (!has(1)) goto original;
        top -= 8;
        const int32_t jump = int16_t(le16(pc + 3));
        pc += 3 + le16(pc + 1) + (ToBool(raw64(top)) ? ptrdiff_t(jump) : 0);
        continue;
      }
      case 0x99: pc += 3 + le16(pc + 1) + ptrdiff_t(int16_t(le16(pc + 3))); continue;
      case 0x3E: pc = stop; continue;

      case 0x12:
        if (!has(1)) goto original;
        put64(top - 8, boolean(568, !ToBool(raw64(top - 8))));
        pc += 1;
        continue;
      case 0x10:
      case 0x11: {
        if (!has(2)) goto original;
        const bool a = ToBool(raw64(top - 8)), b = ToBool(raw64(top - 16));
        top -= 8;
        put64(top - 8, *pc == 0x10 ? boolean(1032, a & b) : boolean(552, a | b));
        pc += 1;
        continue;
      }

      case 0x48:    // b < a, a the last one pushed
      case 0x67: {  // b > a
        if (!has(2)) goto original;
        const uint64_t a = raw64(top - 8), b = raw64(top - 16);
        const bool less = *pc == 0x48;
        uint64_t r;
        if (Texty(a) || Texty(b)) [[unlikely]] {
          if (!IsName(a) || !IsName(b)) goto original;
          const int order = Order(base, BitsOf(b), BitsOf(a));
          r = less ? boolean(624, order < 0) : boolean(1232, order > 0);
        } else {
          const float x = ToFloat(b), y = ToFloat(a);
          r = less ? boolean(608, x < y) : boolean(1216, x > y);
        }
        top -= 8;
        put64(top - 8, r);
        pc += 1;
        continue;
      }
      case 0x49: {  // b == a
        if (!has(2)) goto original;
        const uint64_t a = raw64(top - 8), b = raw64(top - 16);
        const uint32_t ta = TypeOf(a), tb = TypeOf(b);
        uint64_t r;
        if (Texty(a) || Texty(b)) {
          if (!IsName(a) || !IsName(b)) goto original;
          r = boolean(720, Order(base, BitsOf(b), BitsOf(a)) == 0);
        } else if (ta == kFloat || tb == kFloat) {
          r = boolean(704, ToFloat(a) == ToFloat(b));
        } else if (ta == kInt || tb == kInt) {
          r = boolean(688, ToInt(a) == ToInt(b));
        } else {
          r = boolean(672, true);
        }
        top -= 8;
        put64(top - 8, r);
        pc += 1;
        continue;
      }

      case 0x47: {  // b + a, of numbers or text
        if (!has(2)) goto original;
        const uint64_t a = raw64(top - 8), b = raw64(top - 16);
        top -= 8;
        put64(top - 8, Texty(a) || Texty(b) ? Join(ctx, base, slot(top - 8), slot(top), frame, low) : Float(ToFloat(a) + ToFloat(b)));
        pc += 1;
        continue;
      }
      case 0x0A:
      case 0x0B:
      case 0x0C:
      case 0x0D:
      case 0x0E:
      case 0x0F: {  // arithmetic on b and a
        if (!has(2)) goto original;
        const uint64_t a = raw64(top - 8), b = raw64(top - 16);
        if (Texty(a) || Texty(b)) [[unlikely]] goto original;
        const uint32_t op = *pc;
        const float x = ToFloat(b), y = ToFloat(a);
        uint64_t r;
        if (op <= 0x0B && Whole(a) && Whole(b)) {
          const uint32_t i = uint32_t(ToInt(b)), j = uint32_t(ToInt(a));
          r = Int(op == 0x0A ? i + j : i - j);
        } else if (op == 0x0A) {
          r = Float(y + x);
        } else if (op == 0x0B) {
          r = Float(x - y);
        } else if (op == 0x0C) {
          r = Float(x * y);
        } else if (op == 0x0D) {
          r = y == 0.0f ? Value(kErrorText, kText) : Float(x / y);
        } else if (op == 0x0E) {
          r = boolean(1272, std::fabs(y - x) < std::bit_cast<float>(0x3727C5ACu));  // 1e-5
        } else {
          r = boolean(504, x < y);
        }
        top -= 8;
        put64(top - 8, r);
        pc += 1;
        continue;
      }
      case 0x50:
      case 0x51: {  // + 1, - 1
        if (!has(1)) goto original;
        const uint64_t a = raw64(top - 8);
        if (Texty(a)) [[unlikely]] goto original;
        put64(top - 8, Float(*pc == 0x50 ? ToFloat(a) + 1.0f : ToFloat(a) - 1.0f));
        pc += 1;
        continue;
      }
      case 0x18: {
        if (!has(1)) goto original;
        const uint64_t a = raw64(top - 8);
        if (Texty(a)) [[unlikely]] goto original;
        put64(top - 8, Int(uint32_t(ToInt(a))));
        pc += 1;
        continue;
      }
      case 0x3F:
      case 0x60:
      case 0x61:
      case 0x62:
      case 0x63:
      case 0x64:
      case 0x65: {  // remainder, and, or, xor, shifts of b by a
        if (!has(2)) goto original;
        const uint64_t a = raw64(top - 8), b = raw64(top - 16);
        if (Texty(a) || Texty(b)) [[unlikely]] goto original;
        const int32_t i = ToInt(b), j = ToInt(a);
        uint32_t r;
        switch (*pc) {
          case 0x3F:
            if (i == INT32_MIN && j == -1) [[unlikely]] goto original;
            r = j != 0 ? uint32_t(i % j) : 0;
            break;
          case 0x60: r = uint32_t(i & j); break;
          case 0x61: r = uint32_t(i | j); break;
          case 0x62: r = uint32_t(i ^ j); break;
          case 0x63: r = uint32_t(i) << (j & 31); break;
          case 0x64: r = uint32_t(i >> (j & 31)); break;
          default: r = uint32_t(i) >> (j & 31); break;
        }
        top -= 8;
        put64(top - 8, Int(r));
        pc += 1;
        continue;
      }

      case 0x17:  // pop
      case 0x26:  // trace: only pops
        if (!has(1)) goto original;
        top -= 8;
        pc += 1;
        continue;
      case 0x4C:
        put64(top, raw64(top - 8));
        top += 8;
        pc += 1;
        continue;
      case 0x4D: {
        const uint64_t a = raw64(top - 8), b = raw64(top - 16);
        put64(top - 8, b), put64(top - 16, a);
        pc += 1;
        continue;
      }
      case 0x87: {  // the last value into a register
        const uint32_t index = pc[3];
        bank_ready();
        put64(bank + 8 * index, raw64(top - 8));
        if (registers != 0) mark(base, registers + 8 * index, 8);
        pc += 3 + le16(pc + 1);
        continue;
      }
      case 0x88: {
        const uint8_t* const p = pc + 3;
        SplitPool(base, p + 2, address(p + 2), le16(p));
        pc = p + le16(pc + 1);
        continue;
      }

      case 0x52: {  // arguments, their number, object, name: calls the method
        if (!has(1)) goto original;
        const uint64_t name = raw64(top - 8);
        if (!has(2)) goto original;
        const uint64_t object = raw64(top - 16);
        if (TypeOf(object) != kObject) {
          put64(top - 16, kZero);
          top -= 8;
          pc += 1;
          continue;
        }
        if (!has(3) || Texty(raw64(top - 24))) [[unlikely]] goto original;
        const int32_t count = ToInt(raw64(top - 24));
        if (top - stack - 24 < 8 * int64_t(count)) [[unlikely]] goto original;
        const uint32_t text = TypeOf(name) == kText ? BitsOf(name) : Print(ctx, base, slot(top - 8), frame + 1504, 128, low);
        top -= 24;
        pass(count, 240);
        ctx.r3.u64 = BitsOf(object), ctx.r4.u64 = text, ctx.r7.u64 = frame + 240;
        REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, BitsOf(object)))) + 52));
        load();
        put64(top, raw64(at(base, frame + 240)));
        top += 8;
        pc += 1;
        continue;
      }
      case 0x3D: {  // arguments, their number, name: calls the function
        if (!has(2) || Texty(raw64(top - 16))) goto original;
        const int32_t count = ToInt(raw64(top - 16));
        if (top - stack - 16 < 8 * int64_t(count)) [[unlikely]] goto original;
        const uint64_t name = raw64(top - 8);
        const uint32_t text = TypeOf(name) == kText ? BitsOf(name) : Print(ctx, base, slot(top - 8), frame + 1504, 128, low);
        top -= 16;
        pass(count, 256);
        ctx.r3.u64 = script, ctx.r4.u64 = text, ctx.r7.u64 = frame + 256, ctx.r8.u64 = self;
        sub_82407260(ctx, base);
        load();
        put64(top, raw64(at(base, frame + 256)));
        top += 8;
        pc += 1;
        continue;
      }
      case 0x40: {  // arguments, their number, class: a new object, on which the class is called
        if (!has(2) || Texty(raw64(top - 16)) || !IsName(raw64(top - 8))) goto original;
        const int32_t count = ToInt(raw64(top - 16));
        if (top - stack - 16 < 8 * int64_t(count)) [[unlikely]] goto original;
        const uint32_t text = BitsOf(raw64(top - 8));
        const bool array = Read(base, text).head == Letters("Array");
        const uint32_t pool = array ? kArrayPool : kObjectPool;
        if (ld32(at(base, ld32(at(base, pool))) + 12) == 0) [[unlikely]] goto original;
        top -= 16;
        const uint32_t object = array ? NewArray(base) : NewObject(base);
        pass(count, 872);
        ctx.r3.u64 = object, ctx.r4.u64 = text, ctx.r7.u64 = frame + 872;
        REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, object))) + 52));
        load();
        put64(top, Value(object, kObject));
        top += 8;
        pc += 1;
        continue;
      }

      case 0x04:  // next frame
      case 0x05:  // the one before
      case 0x06:  // play
      case 0x07:  // stop
      case 0x81: {  // go to a frame
        const uint32_t op = *pc;
        save();
        ctx.r1.u32 = low;
        ctx.r3.u64 = self, ctx.r4.u64 = op == 0x81 ? le16(pc + 3) : 1, ctx.r5.u64 = 0;
        REX_CALL_INDIRECT_FUNC(ld32(at(base, ld32(at(base, self))) + (op == 0x81 ? 4 : 4 * (op - 2))));
        load();
        pc += op == 0x81 ? 3 + le16(pc + 1) : 1;
        continue;
      }

      case 0x13:
      case 0x14:
      case 0x15:
      case 0x21:
      case 0x29:
      case 0x30:
      case 0x31:
      case 0x32:
      case 0x33:
      case 0x34:
      case 0x35:
      case 0x36:
      case 0x37:
      case 0x3A:
      case 0x42:
      case 0x43:
      case 0x44:
      case 0x66:
      case 0x83:
      case 0x8E:
      case 0x9A:
      case 0x9B:
      original:
        save();
        Original(ctx, base, address(pc), self, script, registers, home);
        load();
        pc = After(pc);
        continue;

      default:  // not in this player
        pc += *pc < 0x80 ? 1 : 3 + le16(pc + 1);
        continue;
    }
  }

  save();
  mark(base, kDepth, 4), mark(base, kStack, 8);
  // The arguments where the original's prologue puts them, in the caller's frame.
  uint8_t* const saved = at(base, home);
  st32(saved + 28, self), st32(saved + 36, script), st32(saved + 44, length), st32(saved + 52, registers != 0 ? registers : frame + 9808);
  ctx.r1.u32 = home;
  ctx.r3.u64 = address(pc);
  return true;
}

}  // namespace tt::native
