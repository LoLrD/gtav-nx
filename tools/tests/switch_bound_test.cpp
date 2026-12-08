// Port 586: rex/codegen/switch_bound.h, the switch bound from the straight-line code before a bctr (ds2-nx).
//  - cmplwi / bgt: K + 1 cases; cmplwi / bge: K cases; clrlwi and andi. masks;
//  - SA2's sub_824D6468 shape (cmplwi r10,67 / bgt, mr r11,r10, a stale clrlwi r11 before): 68 cases, not 8;
//  - a register written between the bound and the bctr loses it; a call clobbers volatile registers;
//  - nothing found: 0.
//
// Build: clang++ -std=c++20 -O2 -static -I sdk/include tools/tests/switch_bound_test.cpp -o sbt && ./sbt
#include "rex/codegen/switch_bound.h"

#include <cstdio>
#include <vector>

using rex::codegen::switch_bound::straightLineSwitchBound;

namespace {

int failures = 0;

void Check(bool ok, const char *what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++failures;
  }
}

// Encoders (PowerPC big-endian words, as numbers).
uint32_t cmplwi(int cr, int ra, int imm) { return (10u << 26) | (uint32_t(cr) << 23) | (uint32_t(ra) << 16) | (imm & 0xFFFF); }
uint32_t bc(int bo, int bi, int disp_bytes) { return (16u << 26) | (uint32_t(bo) << 21) | (uint32_t(bi) << 16) | (disp_bytes & 0xFFFC); }
uint32_t bgt(int cr, int disp) { return bc(12, cr * 4 + 1, disp); }       // branch if GT set
uint32_t ble(int cr, int disp) { return bc(4, cr * 4 + 1, disp); }        // branch if GT clear
uint32_t blt(int cr, int disp) { return bc(12, cr * 4 + 0, disp); }
uint32_t bge(int cr, int disp) { return bc(4, cr * 4 + 0, disp); }        // branch if LT clear
uint32_t mr(int ra, int rs) { return (31u << 26) | (uint32_t(rs) << 21) | (uint32_t(ra) << 16) | (uint32_t(rs) << 11) | (444u << 1); }
uint32_t clrlwi(int ra, int rs, int mb) { return (21u << 26) | (uint32_t(rs) << 21) | (uint32_t(ra) << 16) | (31u << 1) | (uint32_t(mb) << 6); }
uint32_t addi(int rt, int ra, int imm) { return (14u << 26) | (uint32_t(rt) << 21) | (uint32_t(ra) << 16) | (imm & 0xFFFF); }
uint32_t bl(int disp) { return (18u << 26) | (disp & 0x03FFFFFC) | 1u; }
uint32_t b(int disp) { return (18u << 26) | (disp & 0x03FFFFFC); }
const uint32_t nop = 0x60000000u;

// The words placed from `base`; bctr is at base + 4 * words.size().
uint32_t Bound(const std::vector<uint32_t> &w, int index_reg, uint32_t base = 0x1000) {
  auto read = [&](uint32_t addr, uint32_t &word) {
    if (addr < base || addr >= base + 4 * w.size())
      return false;
    word = w[(addr - base) / 4];
    return true;
  };
  return straightLineSwitchBound(read, base + 4 * uint32_t(w.size()), base, uint8_t(index_reg), 64);
}

}  // namespace

int main() {
  // cmplwi cr6,r10,67 / bgt cr6,out : falls through for 0..67 -> 68 cases.
  Check(Bound({cmplwi(6, 10, 67), bgt(6, 0x100)}, 10) == 68, "cmplwi 67 / bgt: 68 cases");
  // cmplwi cr7,r3,5 / bge cr7,out: falls through for 0..4 -> 5 cases (bge branches when LT is clear).
  Check(Bound({cmplwi(7, 3, 5), bge(7, 0x100)}, 3) == 5, "cmplwi 5 / bge: 5 cases");
  // the bound belongs to a value: copied by mr, still bounded through the copy.
  Check(Bound({cmplwi(6, 10, 67), bgt(6, 0x100), mr(11, 10)}, 11) == 68, "bound follows mr");
  // SA2's sub_824D6468: an older clrlwi r11,r11,29 from before r11 was reloaded must not be taken.
  Check(Bound({clrlwi(11, 11, 29), addi(11, 0, 1), cmplwi(6, 10, 67), bgt(6, 0x100), mr(11, 10)}, 11) == 68,
        "a stale clrlwi before the reload is not the bound (68, not 8)");
  // the index register written after the bound: no bound.
  Check(Bound({cmplwi(6, 10, 67), bgt(6, 0x100), addi(10, 10, 1)}, 10) == 0, "the register rewritten after the bound: 0");
  // clrlwi rA,rS,29 : 8 cases (mask 7).
  Check(Bound({nop, clrlwi(4, 4, 29)}, 4) == 8, "clrlwi 29: 8 cases");
  Check(Bound({clrlwi(5, 4, 29), mr(6, 5)}, 6) == 8, "clrlwi then mr: 8 cases");
  // a call between the bound and the bctr clobbers r3-r12 and the CR.
  Check(Bound({cmplwi(6, 10, 67), bgt(6, 0x100), bl(0x400)}, 10) == 0, "a call loses a bound on a volatile register");
  // the compare on another register is not a bound for ours.
  Check(Bound({cmplwi(6, 9, 67), bgt(6, 0x100)}, 10) == 0, "a compare of another register: 0");
  // nothing at all, and an unconditional branch ends the walk.
  Check(Bound({nop, nop}, 3) == 0, "nothing: 0");
  Check(Bound({cmplwi(6, 10, 67), bgt(6, 0x100), b(0x200), nop}, 10) == 0, "the walk stops at an unconditional branch");

  if (failures)
    return 1;
  std::printf("switch_bound: all pass\n");
  return 0;
}
