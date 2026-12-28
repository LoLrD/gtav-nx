#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace gtav::menu {

struct ScriptEdit {
  uint32_t pc;
  std::vector<uint8_t> was, now;
};

uint8_t* WritableGuestRange(uint32_t address, uint32_t size);
uint32_t ScriptByteAddr(uint32_t pages_addr, uint32_t pc);
bool EditScript(uint8_t* base, uint32_t program, uint32_t hash, uint32_t code_len, std::span<const ScriptEdit> edits);

}  // namespace gtav::menu
