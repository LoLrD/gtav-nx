#pragma once

#include "gtav_guest.h"
#include "gtav_hud_scale.h"

#include <rex/ppc/context.h>
#include <rex/ppc/diet_ops.h>
#include <rex/ppc/fma_single.h>
#include <rex/ppc/fpu_fma.h>
#include <rex/ppc/func.h>

#include <bit>
#include <cstdint>
#include <cstring>

REX_EXTERN(sub_83234E90);

namespace gtav::vm {

using namespace gtav::guest;

constexpr uint32_t kPageBits = 14;
constexpr uint32_t kPageMask = (1u << kPageBits) - 1;
constexpr uint32_t kFrame = 384, kCall = 128;

enum ThreadField : uint32_t {
  kState = 8,
  kPc = 12,
  kFp = 16,
  kSp = 20,
  kStackSize = 60,
  kCatchPc = 64,
  kCatchFp = 68,
  kCatchSp = 72
};
enum ProgramField : uint32_t { kCodePages = 8, kNativeCount = 32, kNatives = 44, kProgramHash = 56, kStringPages = 68 };
enum CallField : uint32_t { kCallResult = 0, kCallCount = 4, kCallArgs = 8, kCallVectors = 12 };

constexpr uint32_t kThreadSize = 76;
constexpr uint32_t kStopped = 2;
constexpr uint32_t kAtNative = 0x80000000u;

struct Run {
  uint32_t stack;
  uint32_t globals;
  uint32_t program;
  uint32_t thread;
  uint32_t frame;
};

inline void MarkRun(uint8_t* base, const Run& run) {
  Mark(base, run.stack, Get(Host(base, run.thread + kStackSize)) << 2);
  Mark(base, run.thread, kThreadSize);
}

inline uint32_t FormatInt(int32_t value, char* out) {
  char* to = out;
  if (value < 0) {
    *to++ = '-';
    value = int32_t(0u - uint32_t(value));
  }
  char digits[12];
  uint32_t n = 0;
  do {
    const int32_t rest = value / 10;
    digits[n++] = char('0' + (value - rest * 10));
    value = rest;
  } while (value);
  while (n) *to++ = digits[--n];
  *to = 0;
  return uint32_t(to - out);
}

template <class Probe>
inline void CopyLabel(uint8_t* base, uint32_t to, const char* from, uint32_t room, Probe& probe) {
  uint32_t at = to;
  if (from && *from) {
    while (--room) {
      uint8_t* p = Host(base, at++);
      probe.Write(p, 1);
      *p = uint8_t(*from++);
      if (!*from) break;
    }
  }
  uint8_t* end = Host(base, at);
  probe.Write(end, 1);
  *end = 0;
  MarkCards(base, to, at - to + 1);
}

template <class Probe>
inline void AppendLabel(uint8_t* base, uint32_t to, const char* from, uint32_t room, Probe& probe) {
  const uint32_t length = uint32_t(std::strlen(reinterpret_cast<const char*>(Host(base, to))));
  CopyLabel(base, to + length, from, room - length, probe);
}

template <class Probe>
inline void StoreVectors(uint8_t* base, const uint8_t* call, uint32_t count, Probe& probe) {
  while (count--) {
    const uint32_t to = Get(call + 16 + 4 * count);
    const uint8_t* from = call + 32 + 16 * count;
    uint8_t* p = Host(base, to);
    probe.Write(p, 12);
    std::memcpy(p, from, 4);
    std::memcpy(p + 4, from + 4, 4);
    std::memcpy(p + 8, from + 8, 4);
    Mark(base, to, 12);
  }
}

inline float AsFloat(uint32_t v) { return std::bit_cast<float>(v); }
inline uint32_t AsBits(float v) { return std::bit_cast<uint32_t>(v); }

inline uint32_t FloatMod(uint32_t dividend, uint32_t divisor) {
  const float a = AsFloat(dividend), b = AsFloat(divisor);
  if (b == 0.0f) return 0;
  const float whole = float(int32_t(rex::ppc::fctiwz(double(a / b))));
  return AsBits(float(-rex::ppc::FmaddsSingleKnown(double(whole), double(b), -double(a))));
}

#define VM_BAD_4 &&op_bad, &&op_bad, &&op_bad, &&op_bad
#define VM_BAD_16 VM_BAD_4, VM_BAD_4, VM_BAD_4, VM_BAD_4
#define VM_BAD_64 VM_BAD_16, VM_BAD_16, VM_BAD_16, VM_BAD_16

template <class Probe>
uint32_t Interpret(PPCContext& ctx, uint8_t* const base, const Run& run, Probe& probe, bool after_native) {
  const void* const kOps[256] = {
      &&op_nop,          &&op_iadd,          &&op_isub,          &&op_imul,         &&op_idiv,
      &&op_imod,         &&op_inot,          &&op_ineg,          &&op_ieq,          &&op_ine,
      &&op_igt,          &&op_ige,           &&op_ilt,           &&op_ile,          &&op_fadd,
      &&op_fsub,         &&op_fmul,          &&op_fdiv,          &&op_fmod,         &&op_fneg,
      &&op_feq,          &&op_fne,           &&op_fgt,           &&op_fge,          &&op_flt,
      &&op_fle,          &&op_vadd,          &&op_vsub,          &&op_vmul,         &&op_vdiv,
      &&op_vneg,         &&op_iand,          &&op_ior,           &&op_ixor,         &&op_i2f,
      &&op_f2i,          &&op_f2v,           &&op_push1,         &&op_push2,        &&op_push3,
      &&op_push_u32,     &&op_push_u32,      &&op_dup,           &&op_drop,         &&op_native,
      &&op_enter,        &&op_leave,         &&op_load,          &&op_store,        &&op_store_rev,
      &&op_load_n,       &&op_store_n,       &&op_array8,        &&op_array8_load,  &&op_array8_store,
      &&op_local8,       &&op_local8_load,   &&op_local8_store,  &&op_static8,      &&op_static8_load,
      &&op_static8_store, &&op_iadd_u8,      &&op_imul_u8,       &&op_offset,       &&op_offset_u8,
      &&op_offset_u8_load, &&op_offset_u8_store, &&op_push_s16,  &&op_iadd_s16,     &&op_imul_s16,
      &&op_offset_s16,   &&op_offset_s16_load, &&op_offset_s16_store, &&op_array16, &&op_array16_load,
      &&op_array16_store, &&op_local16,      &&op_local16_load,  &&op_local16_store, &&op_static16,
      &&op_static16_load, &&op_static16_store, &&op_global16,    &&op_global16_load, &&op_global16_store,
      &&op_jump,         &&op_jz,            &&op_jne,           &&op_jeq,          &&op_jle,
      &&op_jlt,          &&op_jge,           &&op_jgt,           &&op_call,         &&op_global24,
      &&op_global24_load, &&op_global24_store, &&op_push_u24,    &&op_switch,       &&op_string,
      &&op_string_hash,  &&op_label_assign,  &&op_label_assign_int, &&op_label_append, &&op_label_append_int,
      &&op_label_copy,   &&op_catch,         &&op_throw,         &&op_call_indirect, &&op_push_m1,
      &&op_push_0,       &&op_push_1,        &&op_push_2,        &&op_push_3,       &&op_push_4,
      &&op_push_5,       &&op_push_6,        &&op_push_7,        &&op_push_fm1,     &&op_push_0,
      &&op_push_f1,      &&op_push_f2,       &&op_push_f3,       &&op_push_f4,      &&op_push_f5,
      &&op_push_f6,      &&op_push_f7,      VM_BAD_64,          VM_BAD_64,         &&op_bad};

  uint8_t* const thread = Host(base, run.thread);
  uint8_t* const program = Host(base, run.program);
  uint8_t* const pages = Host(base, Get(program + kCodePages));
  uint8_t* const globals = Host(base, run.globals);
  uint8_t* const call = Host(base, run.frame + kCall);
  uint8_t* const stack = Host(base, run.stack);
  uint8_t* fp = stack + 4 * uint64_t(Get(thread + kFp));
  uint8_t* sp = stack + 4 * int64_t(int32_t(Get(thread + kSp)) - 1);
  const uint8_t* ip;
  uintptr_t origin;
  uint32_t tos;

#define VM_PC() uint32_t(uintptr_t(ip) - origin)
#define VM_GO(to)                                                                          \
  do {                                                                                     \
    const uint32_t pc_ = (to);                                                             \
    const uint8_t* const entry_ = pages + uint32_t(uint32_t(int32_t(pc_) >> kPageBits) << 2); \
    probe.Read(entry_);                                                                    \
    ip = Host(base, Get(entry_)) + (pc_ & kPageMask);                                      \
    origin = uintptr_t(ip) - pc_;                                                          \
  } while (0)
#define VM_NEXT()             \
  do {                        \
    probe.Code(ip);           \
    goto* kOps[*ip++];        \
  } while (0)
#define VM_SPILL() (probe.Write(sp, 4), Put(sp, tos))
#define VM_PUSH(value) \
  do {                 \
    VM_SPILL();        \
    sp += 4;           \
    tos = (value);     \
  } while (0)
#define VM_FILL() (probe.Read(sp), tos = Get(sp))
#define VM_POP() (sp -= 4, VM_FILL())
#define VM_UNDER() (probe.Read(sp - 4), Get(sp - 4))
#define VM_GUEST(p) uint32_t(uintptr_t(p) - uintptr_t(base))
#define VM_U16(p) uint32_t((p)[0] << 8 | (p)[1])
#define VM_S16(p) uint32_t(int32_t(int16_t(VM_U16(p))))
#define VM_U24(p) uint32_t((p)[0] << 16 | (p)[1] << 8 | (p)[2])

  const auto load = [&](uint32_t at) __attribute__((always_inline)) {
    const uint8_t* p = Host(base, at);
    probe.Read(p);
    return Get(p);
  };
  const auto store = [&](uint32_t at, uint32_t value) __attribute__((always_inline)) {
    uint8_t* p = Host(base, at);
    probe.Write(p, 4);
    Put(p, value);
    Mark(base, at, 4);
  };
  const auto own_load = [&](const uint8_t* p) __attribute__((always_inline)) {
    probe.Read(p);
    return Get(p);
  };
  const auto own_store = [&](uint8_t* p, uint32_t value) __attribute__((always_inline)) {
    probe.Write(p, 4);
    Put(p, value);
  };
  const auto thread_store = [&](uint32_t field, uint32_t value) __attribute__((always_inline)) {
    probe.Write(thread + field, 4);
    Put(thread + field, value);
  };
  const auto index_of = [&](const uint8_t* p) __attribute__((always_inline)) {
    return uint32_t(int32_t(p - stack) >> 2);
  };

  ctx.fpscr.disableFlushMode();
  VM_GO(Get(thread + kPc));
  if (after_native) goto native_done;
  VM_FILL();
  VM_NEXT();

op_nop:
  VM_GO(VM_PC());
  VM_NEXT();

op_iadd:
  tos = VM_UNDER() + tos;
  sp -= 4;
  VM_NEXT();
op_isub:
  tos = VM_UNDER() - tos;
  sp -= 4;
  VM_NEXT();
op_imul:
  tos = VM_UNDER() * tos;
  sp -= 4;
  VM_NEXT();
op_idiv: {
  const uint32_t a = VM_UNDER();
  tos = tos ? uint32_t(rex::ppc::divw(int32_t(a), int32_t(tos))) : a;
  sp -= 4;
  VM_NEXT();
}
op_imod: {
  const uint32_t a = VM_UNDER();
  tos = tos ? a - uint32_t(rex::ppc::divw(int32_t(a), int32_t(tos))) * tos : a;
  sp -= 4;
  VM_NEXT();
}
op_inot:
  tos = tos == 0;
  VM_NEXT();
op_ineg:
  tos = 0u - tos;
  VM_NEXT();

#define VM_COMPARE(type, convert, condition)      \
  {                                               \
    const type a = convert(VM_UNDER());           \
    const type b = convert(tos);                  \
    tos = (condition);                            \
    sp -= 4;                                      \
    VM_NEXT();                                    \
  }
op_ieq:
  VM_COMPARE(uint32_t, uint32_t, a == b)
op_ine:
  VM_COMPARE(uint32_t, uint32_t, a != b)
op_igt:
  VM_COMPARE(int32_t, int32_t, a > b)
op_ige:
  VM_COMPARE(int32_t, int32_t, a >= b)
op_ilt:
  VM_COMPARE(int32_t, int32_t, a < b)
op_ile:
  VM_COMPARE(int32_t, int32_t, a <= b)
op_feq:
  VM_COMPARE(float, AsFloat, a == b)
op_fne:
  VM_COMPARE(float, AsFloat, !(a == b))
op_fgt:
  VM_COMPARE(float, AsFloat, a > b)
op_fge:
  VM_COMPARE(float, AsFloat, !(a < b))
op_flt:
  VM_COMPARE(float, AsFloat, a < b)
op_fle:
  VM_COMPARE(float, AsFloat, !(a > b))
#undef VM_COMPARE

op_fadd:
  tos = AsBits(AsFloat(tos) + AsFloat(VM_UNDER()));
  sp -= 4;
  VM_NEXT();
op_fsub:
  tos = AsBits(AsFloat(VM_UNDER()) - AsFloat(tos));
  sp -= 4;
  VM_NEXT();
op_fmul:
  tos = AsBits(AsFloat(tos) * AsFloat(VM_UNDER()));
  sp -= 4;
  VM_NEXT();
op_fdiv: {
  const uint32_t a = VM_UNDER();
  tos = tos ? AsBits(AsFloat(a) / AsFloat(tos)) : a;
  sp -= 4;
  VM_NEXT();
}
op_fmod: {
  const uint32_t a = VM_UNDER();
  tos = tos ? FloatMod(a, tos) : a;
  sp -= 4;
  VM_NEXT();
}
op_fneg:
  tos ^= 0x80000000u;
  VM_NEXT();

#define VM_VECTOR(combine)                                                \
  {                                                                       \
    const uint32_t bx = own_load(sp - 8), by = own_load(sp - 4), bz = tos; \
    sp -= 12;                                                             \
    const uint32_t ax = own_load(sp - 8), ay = own_load(sp - 4), az = own_load(sp); \
    own_store(sp - 8, combine(ax, bx));                                   \
    own_store(sp - 4, combine(ay, by));                                   \
    tos = combine(az, bz);                                                \
    VM_NEXT();                                                            \
  }
#define VM_ADD(a, b) AsBits(AsFloat(b) + AsFloat(a))
#define VM_SUB(a, b) AsBits(AsFloat(a) - AsFloat(b))
#define VM_MUL(a, b) AsBits(AsFloat(b) * AsFloat(a))
#define VM_DIV(a, b) ((b) ? AsBits(AsFloat(a) / AsFloat(b)) : (a))
op_vadd:
  VM_VECTOR(VM_ADD)
op_vsub:
  VM_VECTOR(VM_SUB)
op_vmul:
  VM_VECTOR(VM_MUL)
op_vdiv:
  VM_VECTOR(VM_DIV)
#undef VM_VECTOR
#undef VM_ADD
#undef VM_SUB
#undef VM_MUL
#undef VM_DIV
op_vneg:
  own_store(sp - 8, own_load(sp - 8) ^ 0x80000000u);
  own_store(sp - 4, own_load(sp - 4) ^ 0x80000000u);
  tos ^= 0x80000000u;
  VM_NEXT();

op_iand:
  tos &= VM_UNDER();
  sp -= 4;
  VM_NEXT();
op_ior:
  tos |= VM_UNDER();
  sp -= 4;
  VM_NEXT();
op_ixor:
  tos ^= VM_UNDER();
  sp -= 4;
  VM_NEXT();
op_i2f:
  tos = AsBits(float(int32_t(tos)));
  VM_NEXT();
op_f2i:
  tos = uint32_t(rex::ppc::fctiwz(double(AsFloat(tos))));
  VM_NEXT();
op_f2v:
  VM_SPILL();
  own_store(sp + 4, tos);
  sp += 8;
  VM_NEXT();

op_push1:
  VM_PUSH(ip[0]);
  ip += 1;
  VM_NEXT();
op_push2:
  VM_PUSH(ip[0]);
  VM_PUSH(ip[1]);
  ip += 2;
  VM_NEXT();
op_push3:
  VM_PUSH(ip[0]);
  VM_PUSH(ip[1]);
  VM_PUSH(ip[2]);
  ip += 3;
  VM_NEXT();
op_push_u32:
  VM_PUSH(Get(ip));
  ip += 4;
  VM_NEXT();
op_dup:
  VM_SPILL();
  sp += 4;
  VM_NEXT();
op_drop:
  VM_POP();
  VM_NEXT();

op_native: {
  const uint32_t counts = ip[0], index = VM_U16(ip + 1);
  ip += 3;
  VM_SPILL();
  const uint32_t top = index_of(sp) + 1;
  const uint32_t args = run.stack + ((top - (counts >> 2)) << 2);
  thread_store(kFp, index_of(fp));
  thread_store(kSp, top);
  thread_store(kPc, VM_PC() - 4);
  MarkRun(base, run);
  if constexpr (Probe::kStops) return kAtNative | counts << 16 | index;
  const uint8_t* const entry = Host(base, Get(program + kNatives) + (index << 2));
  probe.Read(entry);
  const uint32_t guest = Get(entry);
  probe.Call(guest);
  Put(call + kCallResult, counts & 3 ? args : 0);
  Put(call + kCallCount, counts >> 2);
  Put(call + kCallArgs, args);
  Put(call + kCallVectors, 0);
  ctx.r3.u64 = run.frame + kCall;
#if REX_PLATFORM_SWITCH
  const uint32_t program_hash = Get(program + kProgramHash);
  if (hud::IsShopScriptHash(program_hash)) [[unlikely]] {
    if (const auto draw = hud::MatchShopDrawNative(guest, counts); draw != hud::ShopDrawNative::kNone) [[unlikely]] {
      const uint32_t argc = counts >> 2;
      if (top >= argc && top <= Get(thread + kStackSize) && fp >= stack && fp <= stack + 4ull * (top - argc)) {
        hud::ScaleScriptNativeCall(ctx, base, program_hash, draw, VM_PC() - 4, fp, Host(base, args));
      }
    }
  }
#endif
  CallGuest(ctx, base, guest);
  if (const uint32_t state = Get(thread + kState)) return state;
  sp += 4 * (int64_t(counts & 3) - int64_t(counts >> 2));
  if (const uint32_t vectors = Get(call + kCallVectors)) [[unlikely]] StoreVectors(base, call, vectors, probe);
  ctx.fpscr.disableFlushMode();
  VM_FILL();
  VM_NEXT();
}
native_done: {
  const uint32_t counts = ip[1];
  ip += 4;
  sp += 4 * (int64_t(counts & 3) - int64_t(counts >> 2));
  if (const uint32_t vectors = Get(call + kCallVectors)) StoreVectors(base, call, vectors, probe);
  VM_FILL();
  VM_NEXT();
}

op_enter: {
  const uint32_t params = ip[0], locals = VM_U16(ip + 1);
  ip += 4 + ip[3];
  if (int32_t(index_of(sp)) >= int32_t(Get(thread + kStackSize) - locals)) goto fault;
  VM_SPILL();
  sp += 4;
  own_store(sp, index_of(fp));
  fp = sp - 4 * params - 4;
  for (uint32_t i = 1; i <= locals; ++i) own_store(sp + 4 * i, 0);
  sp += 4 * (int64_t(locals) - int64_t(params));
  VM_FILL();
  VM_NEXT();
}
op_leave: {
  const uint32_t params = ip[0], results = ip[1];
  const uint32_t to = own_load(fp + 4 * params);
  const uint32_t frame = own_load(fp + 4 * params + 4);
  const uint8_t* from = sp - 4 * uint64_t(results);
  sp = fp - 4;
  fp = stack + uint32_t(frame << 2);
  VM_GO(to);
  if (results) {
    for (uint32_t i = 1; i < results; ++i) {
      from += 4;
      sp += 4;
      own_store(sp, own_load(from));
    }
    sp += 4;
    if (!to) VM_SPILL();
  }
  if (!to) {
    thread_store(kState, kStopped);
    MarkRun(base, run);
    return kStopped;
  }
  if (!results) VM_FILL();
  VM_NEXT();
}

op_load:
  tos = load(tos);
  VM_NEXT();
op_store:
  store(tos, VM_UNDER());
  sp -= 8;
  VM_FILL();
  VM_NEXT();
op_store_rev: {
  const uint32_t at = VM_UNDER();
  store(at, tos);
  sp -= 4;
  VM_FILL();
  VM_NEXT();
}
op_load_n: {
  uint32_t from = tos;
  uint32_t count = VM_UNDER();
  sp -= 8;
  while (count--) {
    sp += 4;
    own_store(sp, load(from));
    from += 4;
  }
  VM_FILL();
  VM_NEXT();
}
op_store_n: {
  const uint32_t count = VM_UNDER();
  uint32_t at = tos + (count << 2);
  sp -= 8;
  for (uint32_t i = 0; i < count; ++i) {
    at -= 4;
    store(at, own_load(sp));
    sp -= 4;
  }
  VM_FILL();
  VM_NEXT();
}

#define VM_ELEMENT(size)                                \
  const uint32_t array = tos, element = VM_UNDER();     \
  if (element >= load(array)) [[unlikely]] goto fault;  \
  const uint32_t at = array + ((element * (size) + 1) << 2)
op_array8: {
  VM_ELEMENT(ip[0]);
  ip += 1;
  sp -= 4;
  tos = at;
  VM_NEXT();
}
op_array8_load: {
  VM_ELEMENT(ip[0]);
  ip += 1;
  sp -= 4;
  tos = load(at);
  VM_NEXT();
}
op_array8_store: {
  VM_ELEMENT(ip[0]);
  ip += 1;
  store(at, own_load(sp - 8));
  sp -= 12;
  VM_FILL();
  VM_NEXT();
}
op_array16: {
  VM_ELEMENT(VM_U16(ip));
  ip += 2;
  sp -= 4;
  tos = at;
  VM_NEXT();
}
op_array16_load: {
  VM_ELEMENT(VM_U16(ip));
  ip += 2;
  sp -= 4;
  tos = load(at);
  VM_NEXT();
}
op_array16_store: {
  VM_ELEMENT(VM_U16(ip));
  ip += 2;
  store(at, own_load(sp - 8));
  sp -= 12;
  VM_FILL();
  VM_NEXT();
}
#undef VM_ELEMENT

#define VM_SLOTS(name, from, operand, size) \
  op_##name:                                \
  VM_PUSH(VM_GUEST((from) + 4 * (operand))); \
  ip += (size);                             \
  VM_NEXT();                                \
  op_##name##_load:                         \
  VM_PUSH(own_load((from) + 4 * (operand))); \
  ip += (size);                             \
  VM_NEXT();                                \
  op_##name##_store:                        \
  own_store((from) + 4 * (operand), tos);   \
  ip += (size);                             \
  VM_POP();                                 \
  VM_NEXT()
  VM_SLOTS(local8, fp, ip[0], 1);
  VM_SLOTS(static8, stack, ip[0], 1);
  VM_SLOTS(local16, fp, VM_U16(ip), 2);
  VM_SLOTS(static16, stack, VM_U16(ip), 2);
#undef VM_SLOTS

op_iadd_u8:
  tos += ip[0];
  ip += 1;
  VM_NEXT();
op_imul_u8:
  tos *= ip[0];
  ip += 1;
  VM_NEXT();
op_offset:
  tos = VM_UNDER() + (tos << 2);
  sp -= 4;
  VM_NEXT();
op_offset_u8:
  tos += uint32_t(ip[0]) << 2;
  ip += 1;
  VM_NEXT();
op_offset_u8_load:
  tos = load(tos + (uint32_t(ip[0]) << 2));
  ip += 1;
  VM_NEXT();
op_offset_u8_store:
  store(tos + (uint32_t(ip[0]) << 2), VM_UNDER());
  ip += 1;
  sp -= 8;
  VM_FILL();
  VM_NEXT();
op_push_s16:
  VM_PUSH(VM_S16(ip));
  ip += 2;
  VM_NEXT();
op_iadd_s16:
  tos += VM_S16(ip);
  ip += 2;
  VM_NEXT();
op_imul_s16:
  tos *= VM_S16(ip);
  ip += 2;
  VM_NEXT();
op_offset_s16:
  tos += VM_S16(ip) << 2;
  ip += 2;
  VM_NEXT();
op_offset_s16_load:
  tos = load(tos + (VM_S16(ip) << 2));
  ip += 2;
  VM_NEXT();
op_offset_s16_store:
  store(tos + (VM_S16(ip) << 2), VM_UNDER());
  ip += 2;
  sp -= 8;
  VM_FILL();
  VM_NEXT();

op_global16:
  VM_PUSH(own_load(globals) + (VM_U16(ip) << 2));
  ip += 2;
  VM_NEXT();
op_global16_load:
  VM_PUSH(load(own_load(globals) + (VM_U16(ip) << 2)));
  ip += 2;
  VM_NEXT();
op_global16_store:
  store(own_load(globals) + (VM_U16(ip) << 2), tos);
  ip += 2;
  VM_POP();
  VM_NEXT();

#define VM_GLOBAL()                                                  \
  const uint32_t which = VM_U24(ip);                                 \
  ip += 3;                                                           \
  const uint32_t block = own_load(globals + ((which >> 16) & 0xFC)); \
  if (!block) [[unlikely]] goto fault;                               \
  const uint32_t at = block + ((which << 2) & 0xFFFFC)
op_global24: {
  VM_GLOBAL();
  VM_PUSH(at);
  VM_NEXT();
}
op_global24_load: {
  VM_GLOBAL();
  VM_PUSH(load(at));
  VM_NEXT();
}
op_global24_store: {
  VM_GLOBAL();
  store(at, tos);
  VM_POP();
  VM_NEXT();
}
#undef VM_GLOBAL
op_push_u24:
  VM_PUSH(VM_U24(ip));
  ip += 3;
  VM_NEXT();

op_jump:
  VM_GO(VM_PC() + 2 + VM_S16(ip));
  VM_NEXT();
op_jz: {
  const bool skip = tos != 0;
  VM_POP();
  if (skip) goto not_taken;
  goto taken;
}
#define VM_JUMP_UNLESS(condition)               \
  {                                             \
    const int32_t a = int32_t(VM_UNDER());      \
    const int32_t b = int32_t(tos);             \
    sp -= 8;                                    \
    VM_FILL();                                  \
    if (condition) goto not_taken;              \
    goto taken;                                 \
  }
op_jne:
  VM_JUMP_UNLESS(a == b)
op_jeq:
  VM_JUMP_UNLESS(a != b)
op_jle:
  VM_JUMP_UNLESS(a > b)
op_jlt:
  VM_JUMP_UNLESS(a >= b)
op_jge:
  VM_JUMP_UNLESS(a < b)
op_jgt:
  VM_JUMP_UNLESS(a <= b)
#undef VM_JUMP_UNLESS
not_taken:
  ip += 2;
  if (!(VM_PC() & kPageMask)) [[unlikely]] VM_GO(VM_PC());
  VM_NEXT();
taken:
  VM_GO(VM_PC() + 2 + VM_S16(ip));
  VM_NEXT();

op_call: {
  const uint32_t to = VM_U24(ip);
  VM_PUSH(VM_PC() + 3);
  VM_GO(to);
  VM_NEXT();
}
op_call_indirect: {
  const uint32_t to = tos;
  if (!to) goto fault;
  tos = VM_PC();
  VM_GO(to);
  VM_NEXT();
}

op_switch: {
  const uint32_t count = *ip++;
  const uint32_t value = tos;
  VM_GO(VM_PC());
  uint32_t i = 0;
  for (; i < count; ++i, ip += 6) {
    probe.Code(ip);
    if (Get(ip) == value) break;
  }
  if (i < count)
    VM_GO(VM_PC() + 6 + VM_U16(ip + 4));
  else
    VM_GO(VM_PC());
  VM_POP();
  VM_NEXT();
}

op_string:
  tos = load(Get(program + kStringPages) + ((tos >> 12) & 0xFFFFC)) + (tos & kPageMask);
  VM_NEXT();
op_string_hash:
  ctx.r3.u64 = tos;
  ctx.r4.u64 = 0;
  sub_83234E90(ctx, base);
  tos = ctx.r3.u32;
  VM_NEXT();

op_label_assign:
  CopyLabel(base, tos, VM_UNDER() ? reinterpret_cast<const char*>(Host(base, VM_UNDER())) : nullptr, ip[0], probe);
  ip += 1;
  sp -= 8;
  VM_FILL();
  VM_NEXT();
op_label_assign_int: {
  char text[16];
  FormatInt(int32_t(VM_UNDER()), text);
  CopyLabel(base, tos, text, ip[0], probe);
  ip += 1;
  sp -= 8;
  VM_FILL();
  VM_NEXT();
}
op_label_append:
  AppendLabel(base, tos, VM_UNDER() ? reinterpret_cast<const char*>(Host(base, VM_UNDER())) : nullptr, ip[0], probe);
  ip += 1;
  sp -= 8;
  VM_FILL();
  VM_NEXT();
op_label_append_int: {
  char text[16];
  FormatInt(int32_t(VM_UNDER()), text);
  AppendLabel(base, tos, text, ip[0], probe);
  ip += 1;
  sp -= 8;
  VM_FILL();
  VM_NEXT();
}
op_label_copy: {
  const uint32_t to = tos;
  const int32_t room = int32_t(own_load(sp - 4));
  int32_t count = int32_t(own_load(sp - 8));
  sp -= 12;
  if (count > room) {
    sp -= 4 * int64_t(int32_t(uint32_t(count) - uint32_t(room)));
    count = room;
  }
  uint32_t at = to + (uint32_t(count) << 2);
  for (int32_t i = 0; i < count; ++i) {
    at -= 4;
    store(at, own_load(sp));
    sp -= 4;
  }
  const uint32_t last = to + (uint32_t(count) << 2) - 1;
  uint8_t* p = Host(base, last);
  probe.Write(p, 1);
  *p = 0;
  MarkCards(base, last, 1);
  VM_FILL();
  VM_NEXT();
}

op_catch:
  thread_store(kCatchFp, index_of(fp));
  thread_store(kCatchPc, VM_PC());
  thread_store(kCatchSp, index_of(sp) + 1);
  VM_PUSH(0xFFFFFFFFu);
  VM_NEXT();
op_throw: {
  const uint32_t to = Get(thread + kCatchPc);
  if (!to) goto fault;
  fp = stack + uint32_t(Get(thread + kCatchFp) << 2);
  sp = stack + uint32_t(Get(thread + kCatchSp) << 2);
  VM_GO(to);
  VM_NEXT();
}

op_push_m1:
  VM_PUSH(0xFFFFFFFFu);
  VM_NEXT();
op_push_0:
  VM_PUSH(0);
  VM_NEXT();
op_push_1:
  VM_PUSH(1);
  VM_NEXT();
op_push_2:
  VM_PUSH(2);
  VM_NEXT();
op_push_3:
  VM_PUSH(3);
  VM_NEXT();
op_push_4:
  VM_PUSH(4);
  VM_NEXT();
op_push_5:
  VM_PUSH(5);
  VM_NEXT();
op_push_6:
  VM_PUSH(6);
  VM_NEXT();
op_push_7:
  VM_PUSH(7);
  VM_NEXT();
op_push_fm1:
  VM_PUSH(0xBF800000u);
  VM_NEXT();
op_push_f1:
  VM_PUSH(0x3F800000u);
  VM_NEXT();
op_push_f2:
  VM_PUSH(0x40000000u);
  VM_NEXT();
op_push_f3:
  VM_PUSH(0x40400000u);
  VM_NEXT();
op_push_f4:
  VM_PUSH(0x40800000u);
  VM_NEXT();
op_push_f5:
  VM_PUSH(0x40A00000u);
  VM_NEXT();
op_push_f6:
  VM_PUSH(0x40C00000u);
  VM_NEXT();
op_push_f7:
  VM_PUSH(0x40E00000u);
  VM_NEXT();

op_bad:
fault: {
  VM_SPILL();
  if (const uint32_t owner = Get(Host(base, Get(Host(base, ctx.r13.u32)) + 308))) {
    uint8_t* p = Host(base, owner + 16);
    probe.Write(p, 4);
    Put(p, VM_PC());
    Mark(base, owner + 16, 4);
  }
  thread_store(kState, kStopped);
  MarkRun(base, run);
  return kStopped;
}

#undef VM_BAD_4
#undef VM_BAD_16
#undef VM_BAD_64
#undef VM_PC
#undef VM_GO
#undef VM_NEXT
#undef VM_SPILL
#undef VM_PUSH
#undef VM_FILL
#undef VM_POP
#undef VM_UNDER
#undef VM_GUEST
#undef VM_U16
#undef VM_S16
#undef VM_U24
}

}  // namespace gtav::vm
