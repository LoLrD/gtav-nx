#pragma once

#include <rex/cvar.h>
#include <rex/system/xmemory.h>

#include <cstdint>

REXCVAR_DECLARE(bool, gtav_nr_cards);

namespace gtav {

inline void MarkCards(uint8_t* base, uint32_t address, uint32_t length) {
  if (REXCVAR_GET(gtav_nr_cards)) rex::memory::MarkStoreCardsAt(base, address, length);
}

}  // namespace gtav
