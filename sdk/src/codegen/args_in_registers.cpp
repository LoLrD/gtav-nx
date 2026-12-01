/**
 * @file        codegen/args_in_registers.cpp
 * @brief       Arguments in registers (see args_in_registers.h)
 *
 * Soundness rules, in short (the argument is written up in the project documentation):
 *  - Par: registers read before written (by the function or by a fast callee) on some path from the entry
 *    arrive by value.
 *  - A call to anything that is not a fast function (indirect call, hooked function, kernel import, an
 *    ineligible function) reads and may write every argument register and lr. The locals that differ from
 *    ctx are stored before it, the ones that are live afterwards are reloaded. Registers that still hold
 *    their ENTRY value at such a call are forwarded through ctx (Fw): callers store them.
 *  - Scratch registers (r0, r11, r12, f0) are not read by unknown callees; they are synchronised only when
 *    live across the call.
 *  - r3 is returned by value when the function may define it itself (Val); everything else a direct caller
 *    reads after the call, and f1/r3 for indirect callers, is exported through ctx at the exits (Ex).
 *
 * @license     BSD 3-Clause License
 *              See LICENSE file in the project root for full license text.
 */

#include "args_in_registers.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cstring>
#include <deque>
#include <map>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

#include <fmt/format.h>

namespace rex::codegen {
namespace {

// ------------------------------------------------------------------------------------------ registers
using Mask = uint64_t;
constexpr int kNR = 40;
constexpr int kV0 = 26;
constexpr Mask kAll = (Mask{1} << kNR) - 1;
constexpr Mask kTemp = (Mask{1} << 21) | (Mask{1} << 22) | (Mask{1} << 23) | (Mask{1} << 24);
constexpr Mask kFwd = kAll & ~kTemp;  // r3-r10, f1-f13, lr and v0-v13 are forwarded to unknown callees
constexpr Mask kR3 = 1u;
constexpr Mask kF1 = Mask{1} << 8;
constexpr Mask kV1 = Mask{1} << (kV0 + 1);
constexpr Mask kVec = kAll & ~((Mask{1} << kV0) - 1);

const char* const kRegName[kNR] = {"r3",  "r4",  "r5",  "r6",  "r7",  "r8",  "r9", "r10", "f1",  "f2",
                                   "f3",  "f4",  "f5",  "f6",  "f7",  "f8",  "f9", "f10", "f11", "f12",
                                   "f13", "r0",  "r11", "r12", "f0",  "lr",  "v0", "v1",  "v2",  "v3",
                                   "v4",  "v5",  "v6",  "v7",  "v8",  "v9",  "v10", "v11", "v12", "v13"};

inline Mask Bit(int idx) {
  return Mask{1} << idx;
}

inline bool IsWord(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}
inline bool IsHex(char c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'F');
}

int RegIndex(std::string_view id, bool vec) {
  if (id == "lr")
    return 25;
  if (id.size() < 2 || (id[0] != 'r' && id[0] != 'f' && (id[0] != 'v' || !vec)))
    return -1;
  int n = 0;
  for (size_t i = 1; i < id.size(); ++i) {
    if (id[i] < '0' || id[i] > '9')
      return -1;
    n = n * 10 + (id[i] - '0');
    if (n > 99)
      return -1;
  }
  if (id.size() > 2 && id[1] == '0')
    return -1;  // leading zero
  if (id[0] == 'r') {
    if (n >= 3 && n <= 10)
      return n - 3;
    if (n == 0)
      return 21;
    if (n == 11)
      return 22;
    if (n == 12)
      return 23;
    return -1;
  }
  if (id[0] == 'v')
    return n <= 13 ? kV0 + n : -1;
  if (n >= 1 && n <= 13)
    return 7 + n;
  if (n == 0)
    return 24;
  return -1;
}

bool IsVec(int idx) {
  return idx >= kV0;
}

std::string RegAccess(int idx) {  // r3.u64 / f1.f64 / lr / v1
  if (idx == 25 || IsVec(idx))
    return kRegName[idx];
  return fmt::format("{}.{}", kRegName[idx], kRegName[idx][0] == 'f' ? "f64" : "u64");
}
bool IsFp(int idx) {
  return kRegName[idx][0] == 'f';
}
std::string ArgValue(int idx, std::string_view prefix) {  // a register as a fast-call argument
  if (IsVec(idx))
    return fmt::format("simde_mm_load_si128((simde__m128i*){}{}.u8)", prefix, kRegName[idx]);
  return fmt::format("{}{}", prefix, RegAccess(idx));
}

template <typename F>
void ForEachRef(std::string_view s, bool vec, F&& fn) {
  size_t pos = 0;
  while ((pos = s.find("ctx.", pos)) != std::string_view::npos) {
    if (pos > 0 && IsWord(s[pos - 1])) {
      pos += 4;
      continue;
    }
    size_t e = pos + 4;
    while (e < s.size() && IsWord(s[e]))
      ++e;
    int idx = RegIndex(s.substr(pos + 4, e - pos - 4), vec);
    if (idx >= 0)
      fn(idx);
    pos = e;
  }
}

bool HasRef(std::string_view s, bool vec) {
  bool found = false;
  ForEachRef(s, vec, [&](int) { found = true; });
  return found;
}

size_t FindR1(std::string_view s, size_t from) {
  size_t pos = from;
  while ((pos = s.find("ctx.r1", pos)) != std::string_view::npos) {
    const size_t e = pos + 6;
    if ((pos == 0 || !IsWord(s[pos - 1])) && (e == s.size() || !IsWord(s[e])))
      return pos;
    pos = e;
  }
  return std::string_view::npos;
}

bool HasR1(std::string_view s) {
  return FindR1(s, 0) != std::string_view::npos;
}

// ------------------------------------------------------------------------------------------ statements
enum Kind : uint8_t {
  kPlain, kLabel, kGoto, kIfGoto, kIfRet, kRet, kIfOpen, kClose, kBlock, kSwitch, kCase, kDefault,
  kStop, kCallF, kCallU
};

std::string_view Trim(std::string_view s) {
  size_t a = 0;
  size_t b = s.size();
  while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r'))
    ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r'))
    --b;
  return s.substr(a, b - a);
}

bool StartsWith(std::string_view s, std::string_view p) {
  return s.size() >= p.size() && s.substr(0, p.size()) == p;
}
bool EndsWith(std::string_view s, std::string_view p) {
  return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}

bool WritesR1(std::string_view s) {
  if (!StartsWith(s, "ctx.r1."))
    return false;
  size_t q = 7;
  while (q < s.size() && IsWord(s[q]))
    ++q;
  while (q < s.size() && s[q] == ' ')
    ++q;
  if (q + 1 >= s.size())
    return false;
  if (s[q] == '=')
    return s[q + 1] != '=';
  return std::strchr("+-|&^", s[q]) && s[q + 1] == '=';
}

bool StoresR1Frame(std::string_view s) {
  return StartsWith(s, "REX_STORE") && s.find("(ea, ctx.r1.u32)") != std::string_view::npos;
}

/// Definitions of v0-v13 in one statement. The builders write a vector register in two shapes only: as the first
/// argument of simde_mm_store_ps / simde_mm_store_si128 (the whole register) and as `ctx.vN.<member>[k] (op)= `
/// (one element). A whole-register store that opens a single statement is a full definition; any other one (inside
/// a one-line block) and every element store are read-modify-write.
void VectorDefs(std::string_view s, Mask& dfull, Mask& dpart, size_t& restStart) {
  constexpr std::string_view kStorePs = "simde_mm_store_ps(";
  constexpr std::string_view kStoreSi = "simde_mm_store_si128((simde__m128i*)";
  const bool single = std::count(s.begin(), s.end(), ';') <= 1;
  size_t pos = 0;
  while ((pos = s.find("ctx.v", pos)) != std::string_view::npos) {
    size_t e = pos + 4;
    while (e < s.size() && IsWord(s[e]))
      ++e;
    const int idx = (pos > 0 && IsWord(s[pos - 1])) ? -1 : RegIndex(s.substr(pos + 4, e - pos - 4), true);
    if (idx < kV0) {
      pos = e;
      continue;
    }
    size_t m = e;
    if (m < s.size() && s[m] == '.') {
      ++m;
      while (m < s.size() && IsWord(s[m]))
        ++m;
    }
    const std::string_view head = s.substr(0, pos);
    const bool ps = EndsWith(head, kStorePs);
    if ((ps || EndsWith(head, kStoreSi)) && s.substr(m, 2) == ", ") {
      if (single && pos == (ps ? kStorePs : kStoreSi).size()) {
        dfull |= Bit(idx);
        restStart = m;
      } else {
        dpart |= Bit(idx);
      }
    } else if (m < s.size() && s[m] == '[') {
      size_t q = s.find(']', m);
      q = q == std::string_view::npos ? s.size() : q + 1;
      while (q < s.size() && s[q] == ' ')
        ++q;
      const std::string_view lead = Trim(head);
      const bool opens = lead.empty() || EndsWith(lead, "{") || EndsWith(lead, ";");
      const std::string_view op = s.substr(q, 3);
      const bool assign = (StartsWith(op, "=") && !StartsWith(op, "==")) || StartsWith(op, "<<=") ||
                          StartsWith(op, ">>=") ||
                          (op.size() >= 2 && op[1] == '=' && std::strchr("+-|&^*", op[0]) != nullptr);
      if (opens && assign)
        dpart |= Bit(idx);
    } else if (m == e) {
      size_t q = e;
      while (q < s.size() && s[q] == ' ')
        ++q;
      if (q < s.size() && s[q] == '=' && !(q + 1 < s.size() && s[q + 1] == '=')) {
        const std::string_view lead = Trim(head);
        if (single && lead.empty()) {
          dfull |= Bit(idx);
          restStart = q + 1;
        } else if (lead.empty() || EndsWith(lead, "{") || EndsWith(lead, ";")) {
          dpart |= Bit(idx);
        }
      }
    }
    pos = e;
  }
}

/// (use, full-def, partial-def) masks of one statement.
void StmtMasks(std::string_view s, bool vec, Mask& use, Mask& dfull, Mask& dpart) {
  use = dfull = dpart = 0;
  size_t restStart = 0;
  if (vec)
    VectorDefs(s, dfull, dpart, restStart);
  if (restStart == 0 && s.size() > 4 && s.substr(0, 4) == "ctx.") {
    size_t e = 4;
    while (e < s.size() && IsWord(s[e]))
      ++e;
    int idx = RegIndex(s.substr(4, e - 4), false);
    if (idx >= 0) {
      size_t p = e;
      auto skipWs = [&](size_t q) {
        while (q < s.size() && (s[q] == ' ' || s[q] == '\t'))
          ++q;
        return q;
      };
      if (idx == 25) {
        size_t q = skipWs(p);
        if (q < s.size() && s[q] == '=' && !(q + 1 < s.size() && s[q + 1] == '=')) {
          dfull = Bit(idx);
          restStart = q + 1;
        }
      } else if (p < s.size() && s[p] == '.') {
        size_t m0 = p + 1;
        size_t m1 = m0;
        while (m1 < s.size() && IsWord(s[m1]))
          ++m1;
        std::string_view member = s.substr(m0, m1 - m0);
        size_t q = skipWs(m1);
        // full definition: ctx.rN.u64 = / s64 = / f64 =
        if ((member == "u64" || member == "s64" || member == "f64") && q < s.size() && s[q] == '=' &&
            !(q + 1 < s.size() && s[q + 1] == '=')) {
          dfull = Bit(idx);
          restStart = q + 1;
        } else if (!member.empty()) {
          // any other width or a compound assignment: read-modify-write
          size_t r = q;
          if (r < s.size() && (s[r] == '-' || s[r] == '+' || s[r] == '|' || s[r] == '&' || s[r] == '^'))
            ++r;
          else if (r + 1 < s.size() && ((s[r] == '<' && s[r + 1] == '<') || (s[r] == '>' && s[r + 1] == '>')))
            r += 2;
          if (r < s.size() && s[r] == '=' && !(r + 1 < s.size() && s[r + 1] == '=')) {
            dpart = Bit(idx);
            restStart = r + 1;
          }
        }
      }
    }
  }
  ForEachRef(s.substr(restStart), vec, [&](int idx) { use |= Bit(idx); });
  use |= dpart;
}

bool IsLabelName(std::string_view s) {  // loc_[0-9A-F]+
  if (!StartsWith(s, "loc_") || s.size() <= 4)
    return false;
  for (size_t i = 4; i < s.size(); ++i)
    if (!IsHex(s[i]))
      return false;
  return true;
}

bool IsDecl(std::string_view s) {
  static const char* kTypes[] = {"PPCRegister", "PPCXERRegister", "PPCCRRegister", "PPCVRegister",
                                 "PPCFPRegister", "uint32_t", "uint64_t", "PPCContext"};
  if (!EndsWith(s, "{};"))
    return false;
  for (const char* t : kTypes) {
    size_t n = std::strlen(t);
    if (StartsWith(s, t) && (s.size() == n || !IsWord(s[n])))
      return true;
  }
  return false;
}

Kind Classify(std::string_view s, std::string_view& target, std::string_view& callName) {
  target = {};
  callName = {};
  if (s == "return;")
    return kRet;
  if (EndsWith(s, ":") && IsLabelName(s.substr(0, s.size() - 1))) {
    target = s.substr(0, s.size() - 1);
    return kLabel;
  }
  if (StartsWith(s, "goto ") && EndsWith(s, ";") && IsLabelName(s.substr(5, s.size() - 6))) {
    target = s.substr(5, s.size() - 6);
    return kGoto;
  }
  if (StartsWith(s, "if (") && EndsWith(s, ";")) {
    size_t g = s.rfind(") goto ");
    if (g != std::string_view::npos && IsLabelName(s.substr(g + 7, s.size() - g - 8))) {
      target = s.substr(g + 7, s.size() - g - 8);
      return kIfGoto;
    }
  }
  if (StartsWith(s, "if (") && EndsWith(s, ") return;"))
    return kIfRet;
  if (StartsWith(s, "if (") && EndsWith(s, ") {"))
    return kIfOpen;
  if (StartsWith(s, "switch (") && EndsWith(s, ") {"))
    return kSwitch;
  if (s == "}")
    return kClose;
  if (s == "{")
    return kBlock;
  if (StartsWith(s, "case ") && EndsWith(s, ":")) {
    std::string_view num = s.substr(5, s.size() - 6);
    size_t i = (!num.empty() && num[0] == '-') ? 1 : 0;
    bool ok = i < num.size();
    for (; i < num.size() && ok; ++i)
      ok = num[i] >= '0' && num[i] <= '9';
    if (ok)
      return kCase;
  }
  if (s == "default:")
    return kDefault;
  if (StartsWith(s, "__builtin_trap()") || StartsWith(s, "REX_FATAL(") || StartsWith(s, "ppc_longjmp("))
    return kStop;
  if (EndsWith(s, "(ctx, base);")) {
    std::string_view name = s.substr(0, s.size() - 12);
    bool ok = !name.empty() && !(name[0] >= '0' && name[0] <= '9');
    for (char c : name)
      ok = ok && IsWord(c);
    if (ok) {
      if (StartsWith(name, "__imp__") && name.size() > 7)
        name = name.substr(7);
      callName = name;
      return kCallF;
    }
  }
  if (s.find("REX_CALL_INDIRECT_FUNC(") != std::string_view::npos)
    return kCallU;
  return kPlain;
}

struct Fn {
  std::string name;
  size_t bodyIndex = 0;
  bool eligible = false;
  bool hooked = false;
  bool usesR1 = false;
  bool r1Unbalanced = false;
  int n = 0;  // statements including the synthetic return
  std::vector<uint8_t> kind;
  std::vector<Mask> use, dfull, dpart;
  std::vector<int32_t> callee;   // function index for kCallF with a known function, else -1
  std::vector<std::string_view> callName;  // kCallF: called symbol (without __imp__)
  std::vector<uint32_t> succOff; // CSR successor lists, node n = virtual exit
  std::vector<int32_t> succ;
  std::vector<int32_t> rawLine;  // index into the body lines, -1 for the synthetic return
  std::vector<std::string_view> lines;  // body lines (views into the body text)
  size_t firstStmtLine = 0;
};

// ------------------------------------------------------------------------------------------ summaries
struct Site {
  int32_t stmt;
  int32_t callee;  // function index; -1 unknown; -2 exit
  Mask ein;
};

struct Summary {
  Mask dany = 0;
  bool val = false;
  Mask fw = 0;
  Mask par = 0;
  Mask ex = 0;
  Mask dem = 0;
  bool needR1 = false;
  bool w1 = false;
  bool r1par = false;
  std::vector<Site> calls;
};

struct Pass {
  const ArgsInRegistersOptions& opt;
  std::vector<Fn> fns;
  std::vector<Summary> S;
  std::unordered_map<std::string, int> index;
  std::vector<Mask> legacy;      // per function: TEMP registers its legacy body reads (ineligible only)
  std::vector<uint8_t> direct;       // has at least one direct fast caller
  std::vector<std::vector<int>> callers;
  const Mask exported;  // what indirect callers may read after the call: r3, f1 and with vectors v1
  explicit Pass(const ArgsInRegistersOptions& o) : opt(o), exported(kR3 | kF1 | (o.vector ? kV1 : 0)) {}

  int Callee(const Fn& f, int i) const { return f.callee[i]; }
  bool IsFast(int g) const { return g >= 0 && fns[g].eligible && !fns[g].hooked; }
  bool IsHooked(int g) const { return g >= 0 && fns[g].eligible && fns[g].hooked; }
  bool IsNative(int g) const { return g >= 0 && opt.native.count(fns[g].name) != 0; }
};

// ------------------------------------------------------------------------------------------ parsing
void SplitLines(std::string_view text, std::vector<std::string_view>& out) {
  size_t pos = 0;
  while (pos <= text.size()) {
    size_t e = text.find('\n', pos);
    if (e == std::string_view::npos) {
      out.push_back(text.substr(pos));
      break;
    }
    out.push_back(text.substr(pos, e - pos));
    pos = e + 1;
  }
}

/// Parses one emitted function (text begins at or before `DEFINE_REX_FUNC(name) {`). Returns false when the
/// text is not a plain function body we can handle.
bool ParseFunction(Pass& P, Fn& f, std::string_view text, bool excluded) {
  std::vector<std::string_view> all;
  SplitLines(text, all);
  // locate the DEFINE line and the closing brace
  size_t def = 0;
  while (def < all.size() && !StartsWith(all[def], "DEFINE_REX_FUNC("))
    ++def;
  if (def == all.size())
    return false;
  size_t close = all.size();
  while (close > def + 1 && all[close - 1] != "}")
    --close;
  if (close <= def + 1)
    return false;
  --close;  // index of the closing brace
  for (size_t i = def + 1; i < close; ++i)
    f.lines.push_back(all[i]);

  struct Raw {
    std::string_view text;
    int32_t line;
  };
  std::vector<Raw> stmts;
  for (size_t i = 0; i < f.lines.size(); ++i) {
    std::string_view s = Trim(f.lines[i]);
    if (s.empty() || StartsWith(s, "//") || StartsWith(s, "REX_FUNC_PROLOGUE"))
      continue;
    size_t c = s.find("//");
    if (c != std::string_view::npos)
      s = Trim(s.substr(0, c));
    if (s.empty())
      continue;
    if (stmts.empty() && IsDecl(s))
      continue;
    stmts.push_back({s, static_cast<int32_t>(i)});
  }
  int n = static_cast<int>(stmts.size());
  std::vector<std::string_view> target(n), callName(n);
  f.kind.assign(n, kPlain);
  bool ineligible = false;
  bool r1Writes = false;
  bool r1Frame = false;
  f.hooked = excluded;
  for (int i = 0; i < n; ++i) {
    f.kind[i] = Classify(stmts[i].text, target[i], callName[i]);
    std::string_view s = stmts[i].text;
    if (HasR1(s)) {
      f.usesR1 = true;
      r1Writes = r1Writes || WritesR1(s);
      r1Frame = r1Frame || StoresR1Frame(s);
    }
    if (f.kind[i] == kPlain) {
      bool setjmp = s.find("env") != std::string_view::npos &&
                    (s.find("env = ctx") != std::string_view::npos || s.find("ctx = env") != std::string_view::npos ||
                     StartsWith(s, "env"));
      if (setjmp || s.find("ppc_setjmp") != std::string_view::npos)
        ineligible = true;
      else if (StartsWith(s, "ppc_trap(ctx") && !StartsWith(s, "ppc_trap(ctx, base, 0)") &&
               (!P.opt.traps || StartsWith(s, "ppc_trap(ctx, base, 20)") || StartsWith(s, "ppc_trap(ctx, base, 26)")))
        ineligible = true;
      else if (std::count(s.begin(), s.end(), ';') > 1 && (HasRef(s, false) || (P.opt.r1 && HasR1(s))))
        ineligible = true;
    }
  }
  if (P.opt.r1 && r1Writes && !r1Frame) {
    ineligible = true;
    f.r1Unbalanced = true;
  }
  // a body that can fall off its end gets a synthetic `return;`
  if (n == 0 || (f.kind[n - 1] != kRet && f.kind[n - 1] != kGoto && f.kind[n - 1] != kStop)) {
    stmts.push_back({std::string_view(), -1});
    f.kind.push_back(kRet);
    target.push_back({});
    callName.push_back({});
    ++n;
  }
  f.n = n;
  std::unordered_map<std::string_view, int> labels;
  for (int i = 0; i < n; ++i)
    if (f.kind[i] == kLabel)
      labels[target[i]] = i;
  // brace matching
  std::vector<int> stack;
  std::vector<int> closeOf(n, -1);
  std::map<int, std::vector<int>> switchCases;
  std::vector<int> curSw;
  for (int i = 0; i < n; ++i) {
    Kind k = static_cast<Kind>(f.kind[i]);
    if (k == kIfOpen || k == kBlock || k == kSwitch) {
      stack.push_back(i);
      if (k == kSwitch) {
        curSw.push_back(i);
        switchCases[i];
      }
    } else if (k == kClose) {
      if (!stack.empty()) {
        int o = stack.back();
        stack.pop_back();
        closeOf[o] = i;
        if (!curSw.empty() && curSw.back() == o)
          curSw.pop_back();
      }
    } else if ((k == kCase || k == kDefault) && !curSw.empty()) {
      switchCases[curSw.back()].push_back(i);
    }
  }
  f.succOff.assign(n + 1, 0);
  f.succ.clear();
  for (int i = 0; i < n; ++i) {
    f.succOff[i] = static_cast<uint32_t>(f.succ.size());
    Kind k = static_cast<Kind>(f.kind[i]);
    int nxt = (i + 1 < n) ? i + 1 : n;
    auto lab = [&](std::string_view t) -> int {
      auto it = labels.find(t);
      return it == labels.end() ? -1 : it->second;
    };
    if (k == kGoto) {
      int l = lab(target[i]);
      if (l >= 0)
        f.succ.push_back(l);
    } else if (k == kIfGoto) {
      f.succ.push_back(nxt);
      int l = lab(target[i]);
      if (l >= 0)
        f.succ.push_back(l);
    } else if (k == kIfRet) {
      f.succ.push_back(nxt);
      f.succ.push_back(n);
    } else if (k == kRet) {
      f.succ.push_back(n);
    } else if (k == kStop) {
    } else if (k == kSwitch) {
      auto& cs = switchCases[i];
      if (cs.empty())
        f.succ.push_back(nxt);
      else
        for (int c : cs)
          f.succ.push_back(c);
    } else if (k == kIfOpen) {
      f.succ.push_back(nxt);
      if (closeOf[i] >= 0)
        f.succ.push_back(closeOf[i] + 1 < n ? closeOf[i] + 1 : n);
    } else {
      f.succ.push_back(nxt);
    }
  }
  f.succOff[n] = static_cast<uint32_t>(f.succ.size());
  f.use.assign(n, 0);
  f.dfull.assign(n, 0);
  f.dpart.assign(n, 0);
  f.callee.assign(n, -1);
  f.callName.assign(callName.begin(), callName.end());
  f.rawLine.assign(n, -1);
  for (int i = 0; i < n; ++i) {
    f.rawLine[i] = stmts[i].line;
    Kind k = static_cast<Kind>(f.kind[i]);
    if (k == kPlain || k == kIfGoto || k == kIfRet || k == kIfOpen || k == kSwitch || k == kStop)
      StmtMasks(stmts[i].text, P.opt.vector, f.use[i], f.dfull[i], f.dpart[i]);
  }
  f.firstStmtLine = f.lines.size();
  for (int i = 0; i < n; ++i)
    if (f.rawLine[i] >= 0) {
      f.firstStmtLine = static_cast<size_t>(f.rawLine[i]);
      break;
    }
  (void)P;
  f.eligible = !ineligible;
  return true;
}

// ------------------------------------------------------------------------------------------ dataflow
void Phase1(Pass& P) {
  size_t nf = P.fns.size();
  std::vector<std::vector<int>> callees(nf);
  std::vector<Mask> own(nf, 0);
  for (size_t fi = 0; fi < nf; ++fi) {
    Fn& f = P.fns[fi];
    if (!f.eligible)
      continue;
    Mask o = 0;
    bool unk = false;
    bool calls = false;
    bool w1 = false;
    std::vector<int>& cs = callees[fi];
    for (int i = 0; i < f.n; ++i) {
      o |= f.dfull[i] | f.dpart[i];
      Kind k = static_cast<Kind>(f.kind[i]);
      if (k == kCallU) {
        unk = true;
        calls = true;
        w1 = true;
      } else if (k == kCallF) {
        int g = f.callee[i];
        calls = true;
        if (P.IsFast(g)) {
          if (std::find(cs.begin(), cs.end(), g) == cs.end())
            cs.push_back(g);
          w1 = w1 || P.IsNative(g);
        } else {
          unk = true;
          w1 = true;
        }
      }
    }
    Summary& s = P.S[fi];
    s.dany = unk ? kAll : o;
    s.val = (o & kR3) != 0;
    s.needR1 = P.opt.r1 && (f.usesR1 || calls);
    s.w1 = s.needR1 && w1;
  }
  bool changed = true;
  while (changed) {
    changed = false;
    for (size_t fi = 0; fi < nf; ++fi) {
      if (!P.fns[fi].eligible)
        continue;
      Summary& s = P.S[fi];
      Mask d = s.dany;
      bool v = s.val;
      bool w1 = s.w1;
      for (int g : callees[fi]) {
        d |= P.S[g].dany;
        v = v || P.S[g].val;
        w1 = w1 || P.S[g].w1;
      }
      if (d != s.dany || v != s.val || w1 != s.w1) {
        s.dany = d;
        s.val = v;
        s.w1 = w1;
        changed = true;
      }
    }
  }
  for (size_t fi = 0; fi < nf; ++fi)
    P.S[fi].r1par = P.S[fi].needR1 && !P.IsNative(static_cast<int>(fi));
}

void EntryReach(Pass& P, int fi) {
  Fn& f = P.fns[fi];
  int n = f.n;
  std::vector<Mask> in(n + 1, 0);
  std::vector<uint8_t> inq(n + 1, 0);
  in[0] = kAll;
  std::deque<int> work{0};
  inq[0] = 1;
  while (!work.empty()) {
    int i = work.front();
    work.pop_front();
    inq[i] = 0;
    if (i >= n)
      continue;
    Kind k = static_cast<Kind>(f.kind[i]);
    Mask kill;
    if (k == kCallU)
      kill = kAll;
    else if (k == kCallF)
      kill = P.IsFast(f.callee[i]) ? P.S[f.callee[i]].dany : kAll;
    else
      kill = f.dfull[i];
    Mask out = in[i] & ~kill;
    for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e) {
      int j = f.succ[e];
      if (j <= n && (in[j] | out) != in[j]) {
        in[j] |= out;
        if (!inq[j]) {
          inq[j] = 1;
          work.push_back(j);
        }
      }
    }
  }
  Summary& s = P.S[fi];
  s.calls.clear();
  for (int i = 0; i < n; ++i) {
    Kind k = static_cast<Kind>(f.kind[i]);
    if (k == kCallU)
      s.calls.push_back({i, -1, in[i]});
    else if (k == kCallF)
      s.calls.push_back({i, P.IsFast(f.callee[i]) ? f.callee[i] : -1, in[i]});
    else if (k == kRet || k == kIfRet)
      s.calls.push_back({i, -2, in[i]});
  }
}

inline Mask FwEff(const Summary& G) {
  return G.fw & ~G.par;
}

struct EvalResult {
  Mask newpar = 0, newfw = 0, newld = 0;
  std::vector<std::pair<int, Mask>> dem;
  std::vector<Mask> cv, H, A;
};

void Evaluate(Pass& P, int fi, EvalResult& r, bool direct) {
  Fn& f = P.fns[fi];
  Summary& s = P.S[fi];
  int n = f.n;
  r.dem.clear();
  std::vector<const Summary*> gs(n, nullptr);
  for (int i = 0; i < n; ++i)
    if (static_cast<Kind>(f.kind[i]) == kCallF && P.IsFast(f.callee[i]))
      gs[i] = &P.S[f.callee[i]];
  bool val = s.val;
  Mask ex = s.ex;
  std::vector<Mask>& cv = r.cv;
  cv.assign(n + 1, kAll);
  cv[0] = direct ? (kAll & ~s.par) : kAll;
  bool changed = true;
  while (changed) {
    changed = false;
    for (int i = 0; i < n; ++i) {
      Kind k = static_cast<Kind>(f.kind[i]);
      Mask x = cv[i];
      Mask out;
      if (k == kCallU)
        out = kAll;
      else if (k == kCallF) {
        const Summary* G = gs[i];
        if (!G)
          out = kAll;
        else {
          out = x | FwEff(*G) | G->dany;
          if (G->val)
            out &= ~kR3;
        }
      } else {
        out = x & ~(f.dfull[i] | f.dpart[i]);
      }
      for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e) {
        int j = f.succ[e];
        if (j < n) {
          Mask nv = cv[j] & out;
          if (nv != cv[j]) {
            cv[j] = nv;
            changed = true;
          }
        }
      }
    }
  }
  std::vector<Mask>& H = r.H;
  std::vector<Mask>& A = r.A;
  H.assign(n + 1, 0);
  A.assign(n + 1, 0);
  Mask exitVal = (val && direct) ? kR3 : 0;
  Mask exitSoft = (val && !direct) ? kR3 : 0;
  changed = true;
  while (changed) {
    changed = false;
    for (int i = n - 1; i >= 0; --i) {
      Mask oh = 0, oa = 0;
      for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e) {
        oh |= H[f.succ[e]];
        oa |= A[f.succ[e]];
      }
      Kind k = static_cast<Kind>(f.kind[i]);
      Mask uh = 0, us = 0, kill = 0;
      if (k == kCallU) {
        us = (kFwd | oa) & ~cv[i];
        kill = kAll;
      } else if (k == kCallF) {
        const Summary* G = gs[i];
        if (!G) {
          Mask leg = f.callee[i] >= 0 ? P.legacy[f.callee[i]] : 0;
          us = (kFwd | leg | oa) & ~cv[i];
          kill = kAll;
        } else {
          us = G->par | (FwEff(*G) & ~cv[i]);
          kill = G->dany;
        }
      } else if (k == kRet) {
        uh = exitVal;
        us = (ex | exitSoft) & ~cv[i];
      } else if (k == kIfRet) {
        uh = f.use[i] | exitVal;
        us = (ex | exitSoft) & ~cv[i];
      } else {
        uh = f.use[i];
        kill = f.dfull[i];
      }
      Mask nh = uh | (oh & ~kill);
      Mask na = uh | us | (oa & ~kill);
      if (nh != H[i] || na != A[i]) {
        H[i] = nh;
        A[i] = na;
        changed = true;
      }
    }
  }
  r.newpar = H[0];
  r.newld = A[0] & ~H[0];
  if (P.IsNative(fi)) {  // project-written entries read vector arguments from ctx: callers store them
    r.newld |= r.newpar & kVec;
    r.newpar &= ~kVec;
  }
  r.newfw = r.newld;
  for (const Site& st : s.calls) {
    if (st.callee == -1)
      r.newfw |= st.ein & kFwd;
    else if (st.callee == -2)
      r.newfw |= st.ein & ex;
    else
      r.newfw |= st.ein & FwEff(P.S[st.callee]);
  }
  std::map<int, Mask> dem;
  for (int i = 0; i < n; ++i) {
    if (static_cast<Kind>(f.kind[i]) == kCallF && P.IsHooked(f.callee[i])) {
      Mask la = 0;
      for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e)
        la |= A[f.succ[e]];
      if (Mask m = la & P.S[f.callee[i]].dany)
        dem[f.callee[i]] |= m;
      continue;
    }
    const Summary* G = gs[i];
    if (!G)
      continue;
    Mask la = 0;
    for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e)
      la |= A[f.succ[e]];
    Mask m = la & G->dany;
    if (G->val)
      m &= ~kR3;
    if (m)
      dem[f.callee[i]] |= m;
  }
  for (auto& kv : dem)
    r.dem.push_back(kv);
}

void Phase3(Pass& P, const std::vector<int>& order) {
  size_t nf = P.fns.size();
  P.callers.assign(nf, {});
  std::vector<std::vector<int>> callersSet(nf);
  for (size_t fi = 0; fi < nf; ++fi) {
    const Fn& f = P.fns[fi];
    if (!f.eligible)
      continue;
    for (int i = 0; i < f.n; ++i)
      if (static_cast<Kind>(f.kind[i]) == kCallF && P.IsFast(f.callee[i])) {
        auto& v = callersSet[f.callee[i]];
        if (std::find(v.begin(), v.end(), static_cast<int>(fi)) == v.end())
          v.push_back(static_cast<int>(fi));
      }
  }
  P.direct.assign(nf, 0);
  for (size_t g = 0; g < nf; ++g)
    P.direct[g] = !callersSet[g].empty();
  for (auto& v : callersSet)
    std::sort(v.begin(), v.end(), [&](int a, int b) { return P.fns[a].name < P.fns[b].name; });
  for (size_t fi = 0; fi < nf; ++fi) {
    if (!P.fns[fi].eligible)
      continue;
    EntryReach(P, static_cast<int>(fi));
    Summary& s = P.S[fi];
    s.dem = 0;
    s.ex = P.exported & s.dany & ~(s.val ? kR3 : 0u);
  }
  std::deque<int> work(order.begin(), order.end());
  std::vector<uint8_t> inq(nf, 0);
  for (int i : order)
    inq[i] = 1;
  EvalResult r;
  while (!work.empty()) {
    int fi = work.front();
    work.pop_front();
    inq[fi] = 0;
    Summary& s = P.S[fi];
    Evaluate(P, fi, r, P.direct[fi] != 0);
    bool chUp = false;
    if (r.newpar & ~s.par) {
      s.par |= r.newpar;
      chUp = true;
    }
    if (r.newfw & ~s.fw) {
      s.fw |= r.newfw;
      chUp = true;
    }
    for (auto& [g, m] : r.dem) {
      Summary& G = P.S[g];
      if (m & ~G.dem) {
        G.dem |= m;
        Mask nex = (G.dem | P.exported) & G.dany & ~(G.val ? kR3 : 0u);
        if (nex != G.ex) {
          G.ex = nex;
          if (!inq[g]) {
            inq[g] = 1;
            work.push_back(g);
          }
        }
      }
    }
    if (chUp) {
      for (int c : callersSet[fi])
        if (!inq[c]) {
          inq[c] = 1;
          work.push_back(c);
        }
      if (!inq[fi]) {
        inq[fi] = 1;
        work.push_back(fi);
      }
    }
  }
}

// ------------------------------------------------------------------------------------------ emitter
std::vector<std::string> RegNames(Mask mask) {
  std::vector<std::string> out;
  for (int i = 0; i < kNR; ++i)
    if (mask >> i & 1)
      out.push_back(kRegName[i]);
  return out;
}

std::string Prototype(const std::string& name, const Summary& G) {
  std::string ps;
  for (int i = 0; i < kNR; ++i)
    if (G.par >> i & 1)
      ps += fmt::format(", {} p_{}", IsVec(i) ? "simde__m128i" : IsFp(i) ? "double" : "uint64_t", kRegName[i]);
  if (G.r1par)
    ps += ", uint64_t p_r1";
  return fmt::format("extern \"C\" {} __fast_{}(PPCContext& __restrict ctx, uint8_t* base{})",
                     G.val ? "uint64_t" : "void", name, ps);
}

void StoreLines(Mask mask, std::string_view ind, std::vector<std::string>& out) {
  for (int i = 0; i < kNR; ++i)
    if (mask >> i & 1)
      out.push_back(fmt::format("{}ctx.{} = {};", ind, RegAccess(i), RegAccess(i)));
}
void ReloadLines(Mask mask, std::string_view ind, std::vector<std::string>& out) {
  for (int i = 0; i < kNR; ++i)
    if (mask >> i & 1)
      out.push_back(fmt::format("{}{} = ctx.{};", ind, RegAccess(i), RegAccess(i)));
}

/// Replaces ctx.<tracked register> (and ctx.r1 when r1 is local) by the local of the same name in one source line.
std::string ReplaceRefs(std::string_view line, bool r1, bool vec) {
  std::string out;
  out.reserve(line.size());
  size_t pos = 0;
  while (pos < line.size()) {
    size_t p = line.find("ctx.", pos);
    if (p == std::string_view::npos) {
      out.append(line.substr(pos));
      break;
    }
    if (p > 0 && IsWord(line[p - 1])) {
      out.append(line.substr(pos, p + 4 - pos));
      pos = p + 4;
      continue;
    }
    size_t e = p + 4;
    while (e < line.size() && IsWord(line[e]))
      ++e;
    std::string_view id = line.substr(p + 4, e - p - 4);
    out.append(line.substr(pos, p - pos));
    if (RegIndex(id, vec) >= 0 || (r1 && id == "r1"))
      out.append(id);  // drop the `ctx.`
    else
      out.append(line.substr(p, e - p));
    pos = e;
  }
  return out;
}

std::string Join(const std::vector<std::string>& lines) {
  std::string out;
  for (size_t i = 0; i < lines.size(); ++i) {
    out += lines[i];
    out += '\n';
  }
  return out;
}

struct Emitted {
  std::string text;
  std::vector<std::string> protos;
};

}  // namespace

// ------------------------------------------------------------------------------------------ public entry
namespace {

Emitted EmitFunction(Pass& P, int fi, std::string_view prefixLines, bool direct, ArgsInRegistersStats* stats) {
  Fn& f = P.fns[fi];
  Summary& s = P.S[fi];
  EvalResult r;
  Evaluate(P, fi, r, direct);
  if ((r.newpar & ~s.par) || (r.newfw & ~s.fw))
    throw std::runtime_error("args_in_registers: summaries of " + f.name + " are not a fixpoint");
  const std::vector<Mask>& cv = r.cv;
  const std::vector<Mask>& A = r.A;
  int n = f.n;
  Mask ld = r.newld;
  Mask touched = s.par | ld;
  for (int i = 0; i < n; ++i)
    touched |= f.use[i] | f.dfull[i] | f.dpart[i];
  bool exitVal = s.val;
  const bool r1Local = s.needR1;
  const bool r1FromParam = direct && s.r1par;
  const bool r1Restore = r1Local && !r1FromParam && s.w1;

  std::vector<std::string> outHead, outBody;
  Emitted em;
  auto exitCode = [&](int i, std::string_view ind, std::vector<std::string>& out) {
    Mask st = (s.ex | ((exitVal && !direct) ? kR3 : 0u)) & ~cv[i];
    touched |= st;
    if (exitVal && direct)
      touched |= kR3;
    StoreLines(st, ind, out);
    if (r1Restore)
      out.push_back(std::string(ind) + "ctx.r1.u64 = r1_entry;");
    out.push_back(std::string(ind) + ((exitVal && direct) ? "return r3.u64;" : "return;"));
  };
  auto storeR1 = [&](std::string_view ind) {
    if (r1Local)
      outBody.push_back(std::string(ind) + "ctx.r1.u64 = r1.u64;");
  };
  auto reloadR1 = [&](std::string_view ind) {
    if (r1Local)
      outBody.push_back(std::string(ind) + "r1.u64 = ctx.r1.u64;");
  };
  std::vector<int> rawToStmt(f.lines.size(), -1);
  for (int i = 0; i < n; ++i)
    if (f.rawLine[i] >= 0)
      rawToStmt[f.rawLine[i]] = i;
  for (size_t rl = 0; rl < f.lines.size(); ++rl) {
    std::string_view line = f.lines[rl];
    if (rl < f.firstStmtLine) {
      outHead.push_back(std::string(line));
      continue;
    }
    int i = rawToStmt[rl];
    if (i < 0) {
      outBody.push_back(std::string(line));
      continue;
    }
    Kind k = static_cast<Kind>(f.kind[i]);
    size_t indEnd = 0;
    while (indEnd < line.size() && (line[indEnd] == '\t' || line[indEnd] == ' '))
      ++indEnd;
    std::string ind(line.substr(0, indEnd));
    if (k == kRet) {
      exitCode(i, ind, outBody);
    } else if (k == kIfRet) {
      std::string_view t = Trim(line);
      std::string cond(t.substr(4, t.size() - 4 - 9));  // between "if (" and ") return;"
      cond = ReplaceRefs(cond, r1Local, P.opt.vector);
      outBody.push_back(fmt::format("{}if ({}) {{", ind, cond));
      exitCode(i, ind + "\t", outBody);
      outBody.push_back(ind + "}");
    } else if (k == kCallU || (k == kCallF && !P.IsFast(f.callee[i]))) {
      Mask la = 0;
      for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e)
        la |= A[f.succ[e]];
      Mask leg = (k == kCallF && f.callee[i] >= 0) ? P.legacy[f.callee[i]] : 0;
      Mask stores = (kFwd | leg | la) & ~cv[i];
      touched |= stores | la;
      if (stats)
        ++stats->unknownSites;
      StoreLines(stores, ind, outBody);
      storeR1(ind);
      outBody.push_back(std::string(line));
      ReloadLines(la, ind, outBody);
      reloadR1(ind);
    } else if (k == kCallF) {
      const Summary& G = P.S[f.callee[i]];
      const std::string& gname = P.fns[f.callee[i]].name;
      Mask stores = FwEff(G) & ~cv[i];
      Mask la = 0;
      for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e)
        la |= A[f.succ[e]];
      Mask rl2 = la & G.dany & ~(G.val ? kR3 : 0u);
      if (rl2 & ~G.ex)
        throw std::runtime_error("args_in_registers: reload after call to " + gname + " not exported");
      touched |= stores | rl2 | G.par;
      std::string call = fmt::format("__fast_{}(ctx, base", gname);
      for (int q = 0; q < kNR; ++q)
        if (G.par >> q & 1) {
          call += ", ";
          call += ArgValue(q, "");
        }
      if (G.r1par)
        call += ", r1.u64";
      call += ")";
      const bool r1Sync = P.IsNative(f.callee[i]);
      if (stats) {
        ++stats->fastSites;
        for (int q = 0; q < kNR; ++q)
          stats->argsByValue += (G.par >> q & 1);
      }
      StoreLines(stores, ind, outBody);
      if (r1Sync)
        storeR1(ind);
      if (P.opt.poison) {
        Mask pm = G.dany & ~FwEff(G);
        outBody.push_back(fmt::format("{}ME_ARGS_POISON(0x{:X});", ind, pm));
      }
      if (G.val && (la & kR3)) {
        touched |= kR3;
        outBody.push_back(fmt::format("{}r3.u64 = {};", ind, call));
      } else {
        outBody.push_back(fmt::format("{}{};", ind, call));
      }
      ReloadLines(rl2, ind, outBody);
      if (r1Sync)
        reloadR1(ind);
    } else {
      outBody.push_back(ReplaceRefs(line, r1Local, P.opt.vector));
    }
  }
  if (f.rawLine[n - 1] < 0)
    exitCode(n - 1, "\t", outBody);

  // lint: no statement may still address a tracked register through ctx except the sync copies
  for (const std::string& ln : outBody) {
    if (!HasRef(ln, P.opt.vector))
      continue;
    // sync copies: ctx.X = X;  or  X = ctx.X;
    std::string_view t = Trim(ln);
    bool ok = false;
    if (StartsWith(t, "ctx.") && EndsWith(t, ";")) {
      size_t eq = t.find(" = ");
      if (eq != std::string_view::npos) {
        std::string_view l = t.substr(4, eq - 4);
        std::string_view rr = t.substr(eq + 3, t.size() - eq - 4);
        auto root = [](std::string_view x) { return x.substr(0, x.find('.')); };
        ok = root(l) == root(rr) && rr.find("ctx.") == std::string_view::npos;
      }
    } else if (EndsWith(t, ";")) {
      size_t eq = t.find(" = ctx.");
      if (eq != std::string_view::npos) {
        std::string_view l = t.substr(0, eq);
        std::string_view rr = t.substr(eq + 7, t.size() - eq - 8);
        auto root = [](std::string_view x) { return x.substr(0, x.find('.')); };
        ok = root(l) == root(rr);
      }
    }
    if (!ok)
      throw std::runtime_error("args_in_registers: " + f.name + ": statement still uses ctx: " + ln);
  }
  if (r1Local)
    for (const std::string& ln : outBody) {
      if (!HasR1(ln))
        continue;
      std::string_view t = Trim(ln);
      if (t != "ctx.r1.u64 = r1.u64;" && t != "r1.u64 = ctx.r1.u64;" && t != "ctx.r1.u64 = r1_entry;")
        throw std::runtime_error("args_in_registers: " + f.name + ": statement still uses ctx.r1: " + ln);
    }

  std::vector<std::string> decls;
  for (int i = 0; i < kNR; ++i)
    if (touched >> i & 1)
      decls.push_back(i == 25 ? "\tuint64_t lr{};"
                              : fmt::format("\t{} {}{{}};", IsVec(i) ? "PPCVRegister" : "PPCRegister", kRegName[i]));
  if (r1Local)
    decls.push_back("\tPPCRegister r1{};");
  std::vector<std::string> init;
  Mask paramRegs = direct ? s.par : 0;
  if (!direct)
    ld |= s.par;
  for (int i = 0; i < kNR; ++i)
    if (paramRegs >> i & 1)
      init.push_back(IsVec(i) ? fmt::format("\tsimde_mm_store_si128((simde__m128i*){}.u8, p_{});", kRegName[i], kRegName[i])
                              : fmt::format("\t{} = p_{};", RegAccess(i), kRegName[i]));
  for (int i = 0; i < kNR; ++i)
    if ((ld & ~paramRegs) >> i & 1)
      init.push_back(fmt::format("\t{} = ctx.{};", RegAccess(i), RegAccess(i)));
  if (r1FromParam)
    init.push_back("\tr1.u64 = p_r1;");
  else if (r1Local)
    init.push_back("\tr1.u64 = ctx.r1.u64;");
  if (r1Restore)
    init.push_back("\tconst uint64_t r1_entry = r1.u64;");
  if (stats && !direct)
    ++stats->combined;
  if (stats && r1FromParam)
    ++stats->r1ByValue;

  auto instrument = [&](std::vector<std::string>& head, int kindId) {
    if (P.opt.instrument)
      head.insert(head.begin() + (head.empty() ? 0 : 1), fmt::format("\tME_ARGS_COUNT(\"{}\", {});", f.name, kindId));
  };
  std::string result(prefixLines);
  if (!direct) {
    std::vector<std::string> head = outHead;
    instrument(head, 0);
    result += fmt::format("DEFINE_REX_FUNC({}) {{\n", f.name);
    result += Join(head) + Join(decls) + Join(init) + Join(outBody) + "}\n";
    em.text = std::move(result);
    return em;
  }
  std::string wargs;
  for (int i = 0; i < kNR; ++i)
    if (s.par >> i & 1)
      wargs += ", " + ArgValue(i, "ctx.");
  const bool wrapperRestore = s.r1par && s.w1;
  if (s.r1par)
    wargs += wrapperRestore ? ", r1_entry" : ", ctx.r1.u64";
  std::vector<std::string> wrapper = {fmt::format("DEFINE_REX_FUNC({}) {{", f.name), "\tREX_FUNC_PROLOGUE();"};
  if (P.opt.instrument)
    wrapper.push_back(fmt::format("\tME_ARGS_COUNT(\"{}\", 1);", f.name));
  if (wrapperRestore)
    wrapper.push_back("\tconst uint64_t r1_entry = ctx.r1.u64;");
  if (s.val)
    wrapper.push_back(fmt::format("\tctx.r3.u64 = __fast_{}(ctx, base{});", f.name, wargs));
  else
    wrapper.push_back(fmt::format("\t__fast_{}(ctx, base{});", f.name, wargs));
  if (wrapperRestore)
    wrapper.push_back("\tctx.r1.u64 = r1_entry;");
  wrapper.push_back("}");
  std::vector<std::string> head = outHead;
  instrument(head, 2);
  std::string prototype = Prototype(f.name, s);
  if (P.opt.native.count(f.name)) {
    result += prototype + ";\n";
    prototype.replace(prototype.find("__fast_"), 7, "__orig_fast_");
  }
  result += Join(wrapper) + "\n" + prototype + " {\n" + Join(head) + Join(decls) + Join(init) + Join(outBody) + "}\n";
  em.text = std::move(result);
  return em;
}

}  // namespace

void ApplyArgsInRegisters(const std::vector<std::string>& names, std::vector<std::string>& bodies,
                          std::vector<std::vector<std::string>>& declarations,
                          const ArgsInRegistersOptions& options, ArgsInRegistersStats* stats) {
  Pass P(options);
  size_t total = bodies.size();
  declarations.assign(total, {});
  // pass 1: parse
  std::vector<int> fnOfBody(total, -1);
  std::vector<std::string> prefix(total);
  std::vector<std::vector<std::string>> callNames(total);
  P.fns.reserve(total);
  for (size_t b = 0; b < total; ++b) {
    const std::string& text = bodies[b];
    if (text.empty() || text.find("DEFINE_REX_FUNC(") == std::string::npos)
      continue;
    Fn f;
    f.name = names[b];
    f.bodyIndex = b;
    bool excluded = options.excluded.count(f.name) != 0;
    if (!ParseFunction(P, f, text, excluded))
      continue;
    // the prefix is everything before the DEFINE line (stubs, extern declarations of mid-asm hooks)
    size_t d = text.find("DEFINE_REX_FUNC(");
    prefix[b] = text.substr(0, d);
    fnOfBody[b] = static_cast<int>(P.fns.size());
    P.index[f.name] = static_cast<int>(P.fns.size());
    P.fns.push_back(std::move(f));
  }
  // resolve callee indices (second parse of the call names is cheap: names come from the statement lines)
  P.S.assign(P.fns.size(), Summary());
  P.legacy.assign(P.fns.size(), 0);
  for (size_t fi = 0; fi < P.fns.size(); ++fi) {
    Fn& f = P.fns[fi];
    for (int i = 0; i < f.n; ++i) {
      if (static_cast<Kind>(f.kind[i]) != kCallF)
        continue;
      std::string_view cn = f.callName[i];
      auto it = P.index.find(std::string(cn));
      f.callee[i] = it == P.index.end() ? -1 : it->second;
    }
  }
  // ineligible functions: TEMP registers their legacy body reads
  for (size_t fi = 0; fi < P.fns.size(); ++fi)
    if (!P.fns[fi].eligible || P.fns[fi].hooked) {
      Mask m = 0;
      for (int i = 0; i < P.fns[fi].n; ++i)
        m |= P.fns[fi].use[i];
      P.legacy[fi] = m & kTemp;
    }
  Phase1(P);
  // phase 3 in name order (same as the reference implementation)
  std::vector<int> order;
  for (size_t fi = 0; fi < P.fns.size(); ++fi)
    if (P.fns[fi].eligible)
      order.push_back(static_cast<int>(fi));
  std::sort(order.begin(), order.end(), [&](int a, int b) { return P.fns[a].name < P.fns[b].name; });
  Phase3(P, order);
  if (stats) {
    stats->functions = P.fns.size();
    stats->eligible = order.size();
    for (const Fn& f : P.fns)
      stats->r1Unbalanced += f.r1Unbalanced;
  }
  // emission
  std::vector<std::unordered_set<std::string>> protoSeen(total);
  for (size_t fi = 0; fi < P.fns.size(); ++fi) {
    Fn& f = P.fns[fi];
    if (!f.eligible)
      continue;
    size_t b = f.bodyIndex;
    bool direct = P.direct[fi] != 0;
    Emitted em = EmitFunction(P, static_cast<int>(fi), prefix[b], direct, stats);
    auto need = [&](int g) {
      if (g < 0 || !P.fns[g].eligible || !P.direct[g])
        return;
      if (protoSeen[b].insert(P.fns[g].name).second)
        declarations[b].push_back(Prototype(P.fns[g].name, P.S[g]) + ";");
    };
    if (direct)
      need(static_cast<int>(fi));
    for (int i = 0; i < f.n; ++i)
      if (static_cast<Kind>(f.kind[i]) == kCallF && P.IsFast(f.callee[i]))
        need(f.callee[i]);
    // keep the blank line that separates functions
    std::string text = std::move(em.text);
    text += "\n";
    bodies[b] = std::move(text);
  }
}

namespace {

int LocalIndex(std::string_view id) {
  if (id == "ctr")
    return 200;
  if (id.size() == 3 && id[0] == 'c' && id[1] == 'r' && id[2] >= '0' && id[2] <= '7')
    return 192 + (id[2] - '0');
  if (id.size() < 2 || (id[0] != 'r' && id[0] != 'f' && id[0] != 'v'))
    return -1;
  if (id.size() > 2 && id[1] == '0')
    return -1;
  int n = 0;
  for (size_t i = 1; i < id.size(); ++i) {
    if (id[i] < '0' || id[i] > '9' || i > 3)
      return -1;
    n = n * 10 + (id[i] - '0');
  }
  if (id[0] == 'r')
    return n < 32 ? n : -1;
  if (id[0] == 'f')
    return n < 32 ? 32 + n : -1;
  return n < 128 ? 64 + n : -1;
}

std::string LocalName(int idx) {
  if (idx == 200)
    return "ctr";
  if (idx >= 192)
    return fmt::format("cr{}", idx - 192);
  if (idx >= 64)
    return fmt::format("v{}", idx - 64);
  if (idx >= 32)
    return fmt::format("f{}", idx - 32);
  return fmt::format("r{}", idx);
}

bool NonVolatile(int idx) {
  return (idx >= 14 && idx < 32) || (idx >= 46 && idx < 64) || (idx >= 78 && idx < 96) || (idx >= 128 && idx < 192) ||
         (idx >= 194 && idx <= 196);
}

using LocalSet = std::bitset<201>;

void LocalMasks(std::string_view s, LocalSet& use, LocalSet& def) {
  use.reset();
  def.reset();
  if (StartsWith(s, "const auto s_"))
    return;
  if (StartsWith(s, "ctx.") && EndsWith(s, ";")) {
    size_t eq = s.find(" = ");
    if (eq != std::string_view::npos && s.substr(4, eq - 4) == s.substr(eq + 3, s.size() - eq - 4))
      return;
  }
  const bool vectorStore = StartsWith(s, "simde_mm_store") && s.find("REX_RAW_ADDR(") != std::string_view::npos;
  size_t frameValue = std::string_view::npos;
  if (StartsWith(s, "REX_STORE")) {
    size_t open = s.find('(');
    size_t comma = s.find(", ", open);
    if (open != std::string_view::npos && comma != std::string_view::npos &&
        s.substr(open + 1, comma - open - 1).find("ctx.r1.") != std::string_view::npos)
      frameValue = comma;
  }
  const bool mfcr = s.find(" ? 0x") != std::string_view::npos && s.find(" : 0;") != std::string_view::npos;
  auto wordEnd = [&](size_t p) {
    while (p < s.size() && IsWord(s[p]))
      ++p;
    return p;
  };
  int target = -1;
  size_t rest = 0;
  size_t start = (StartsWith(s, "--") || StartsWith(s, "++")) ? 2 : 0;
  size_t e = wordEnd(start);
  if (int idx = LocalIndex(s.substr(start, e - start)); idx >= 0 && e < s.size()) {
    size_t q = e;
    bool rmw = start == 2;
    bool assign = false;
    if (s[q] == '.') {
      size_t m = wordEnd(q + 1);
      q = m;
      if (m < s.size() && (s[m] == '(' || s[m] == '<')) {
        assign = true;
      } else {
        while (q < s.size() && s[q] == '[') {
          size_t close = s.find(']', q);
          q = close == std::string_view::npos ? s.size() : close + 1;
        }
        while (q < s.size() && s[q] == ' ')
          ++q;
        if (q + 1 < s.size() && s[q] == '=' && s[q + 1] != '=')
          assign = true;
        else if (q + 1 < s.size() && std::strchr("+-*/%|&^", s[q]) && s[q + 1] == '=')
          rmw = true;
        else if (q + 2 < s.size() && ((s[q] == '<' && s[q + 1] == '<') || (s[q] == '>' && s[q + 1] == '>')) &&
                 s[q + 2] == '=')
          rmw = true;
        else if (q + 1 < s.size() && ((s[q] == '+' && s[q + 1] == '+') || (s[q] == '-' && s[q + 1] == '-')))
          rmw = true;
      }
    } else {
      while (q < s.size() && s[q] == ' ')
        ++q;
      if (q + 1 < s.size() && s[q] == '=' && s[q + 1] != '=')
        assign = true;
    }
    if (assign || rmw) {
      target = idx;
      rest = e;
      if (rmw)
        use.set(idx);
    }
  }
  if (target < 0) {
    for (std::string_view st : {std::string_view("simde_mm_store_si128((simde__m128i*)"),
                                std::string_view("simde_mm_store_ps("), std::string_view("simde_mm_storeu_ps("),
                                std::string_view("memcpy(")}) {
      if (!StartsWith(s, st))
        continue;
      size_t b0 = st.size();
      if (b0 < s.size() && s[b0] == '&')
        ++b0;
      size_t e0 = wordEnd(b0);
      int idx = LocalIndex(s.substr(b0, e0 - b0));
      if (idx >= 0 && e0 < s.size() && s[e0] == '.') {
        target = idx;
        rest = e0;
      }
      break;
    }
  }
  size_t pos = rest;
  while (pos < s.size()) {
    if (!IsWord(s[pos]) || (pos > 0 && (IsWord(s[pos - 1]) || s[pos - 1] == '.'))) {
      ++pos;
      continue;
    }
    size_t we = wordEnd(pos);
    int idx = LocalIndex(s.substr(pos, we - pos));
    if (idx >= 0 && we < s.size() && (s[we] == '.' || s[we] == ';' || s[we] == ',' || s[we] == ')')) {
      const bool save = (NonVolatile(idx) && ((idx >= 64 && idx < 192 && vectorStore) ||
                                              (idx < 64 && frameValue != std::string_view::npos && pos > frameValue))) ||
                        (mfcr && idx >= 192 && idx < 200);
      if (!save)
        use.set(idx);
    }
    pos = we;
  }
  if (target >= 0)
    def.set(target);
}

}  // namespace

void FindUninitializedLocalReads(std::string_view functionText, std::vector<std::string>& definite,
                                 std::vector<std::string>& possible) {
  definite.clear();
  possible.clear();
  ArgsInRegistersOptions opt;
  Pass P(opt);
  Fn f;
  if (!ParseFunction(P, f, functionText, false))
    return;
  const int n = f.n;
  std::vector<LocalSet> use(n), def(n);
  for (int i = 0; i < n; ++i) {
    if (f.rawLine[i] < 0)
      continue;
    std::string_view t = Trim(f.lines[f.rawLine[i]]);
    size_t c = t.find("//");
    if (c != std::string_view::npos)
      t = Trim(t.substr(0, c));
    LocalMasks(t, use[i], def[i]);
  }
  std::vector<LocalSet> must(n + 1), may(n + 1);
  std::vector<uint8_t> seen(n + 1, 0);
  for (auto& m : must)
    m.set();
  must[0].reset();
  seen[0] = 1;
  bool changed = true;
  while (changed) {
    changed = false;
    for (int i = 0; i < n; ++i) {
      if (!seen[i])
        continue;
      LocalSet outMust = must[i] | def[i];
      LocalSet outMay = may[i] | def[i];
      for (uint32_t e = f.succOff[i]; e < f.succOff[i + 1]; ++e) {
        int j = f.succ[e];
        if (j > n)
          continue;
        LocalSet nm = seen[j] ? (must[j] & outMust) : outMust;
        LocalSet ny = may[j] | outMay;
        if (!seen[j] || nm != must[j] || ny != may[j]) {
          seen[j] = 1;
          must[j] = nm;
          may[j] = ny;
          changed = true;
        }
      }
    }
  }
  LocalSet def1, poss1;
  for (int i = 0; i < n; ++i) {
    if (!seen[i])
      continue;
    def1 |= use[i] & ~may[i];
    poss1 |= use[i] & may[i] & ~must[i];
  }
  for (int idx = 0; idx < 201; ++idx) {
    if (def1.test(idx))
      definite.push_back(LocalName(idx));
    else if (poss1.test(idx))
      possible.push_back(LocalName(idx));
  }
}

}  // namespace rex::codegen
