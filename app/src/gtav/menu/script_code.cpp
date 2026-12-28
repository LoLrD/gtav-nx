#include "script_code.h"

#include "../gtav_guest.h"

#include <rex/logging.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>

namespace gtav::menu {

uint8_t* WritableGuestRange(uint32_t address, uint32_t size) {
  if (!address || !size || address > UINT32_MAX - (size - 1)) return nullptr;
  auto* memory = REX_KERNEL_MEMORY();
  auto* heap = memory->LookupHeap(address);
  const uint32_t last = address + size - 1;
  if (!heap || memory->LookupHeap(last) != heap) return nullptr;
  if (heap->QueryRangeAccess(address, last) != rex::memory::PageAccess::kReadWrite) return nullptr;
  return memory->TranslateVirtual<uint8_t*>(address);
}

uint32_t ScriptByteAddr(uint32_t pages_addr, uint32_t pc) {
  using gtav::guest::Get;
  const uint32_t page_entry_addr = pages_addr + ((pc >> 14) << 2);
  const uint8_t* page_entry = WritableGuestRange(page_entry_addr, 4);
  if (!page_entry) return 0;
  const uint32_t page_addr = Get(page_entry);
  if (!page_addr) return 0;
  return page_addr + (pc & 0x3FFFu);
}

bool EditScript(uint8_t* base, uint32_t program, uint32_t hash, uint32_t code_len, std::span<const ScriptEdit> edits) {
  using gtav::guest::Get;
  const uint8_t* p = WritableGuestRange(program, 0x40);
  if (!p || Get(p + 56) != hash) return false;
  const uint32_t pages_addr = Get(p + 8);
  bool same = Get(p + 16) == code_len;
  for (const ScriptEdit& edit : edits)
    for (uint32_t i = 0; same && i < edit.was.size(); ++i) {
      const uint8_t* byte = WritableGuestRange(ScriptByteAddr(pages_addr, edit.pc + i), 1);
      same = byte && *byte == edit.was[i];
    }
  if (!same) {
    REXLOG_WARN("[menu] script 0x{:08X} is not the expected one: left as it is", hash);
    return false;
  }
  for (const ScriptEdit& edit : edits)
    for (uint32_t i = 0; i < edit.now.size(); ++i) {
      const uint32_t at = ScriptByteAddr(pages_addr, edit.pc + i);
      *WritableGuestRange(at, 1) = edit.now[i];
      gtav::guest::Mark(base, at, 1);
    }
  return true;
}

}  // namespace gtav::menu
