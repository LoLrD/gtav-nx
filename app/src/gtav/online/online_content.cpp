#include "online_content.h"

#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "online_saves.h"

#include <rex/logging.h>
#include <rex/system/function_dispatcher.h>
#include <rex/system/kernel_state.h>

#include <cstdint>
#include <set>
#include <string>

namespace {

using namespace gtav::guest;

constexpr uint32_t At(uint32_t offset) { return (0x82u << 24) + offset; }

constexpr uint32_t kHasAnimDictLoaded = At(0x0CF0DF0), kDoesAnimDictExist = At(0x0CF0D68);

PPCFunc* g_has_anim_dict_loaded = nullptr;
PPCFunc* g_does_anim_dict_exist = nullptr;
std::set<std::string> g_missing;

uint32_t Word(uint8_t* base, uint32_t at) { return Get(Host(base, at)); }

void HasAnimDictLoaded(PPCContext& ctx, uint8_t* base) {
  const uint32_t call = ctx.r3.u32;
  const uint32_t name = Word(base, Word(base, call + 8));
  rex::ppc::CallGuest(g_has_anim_dict_loaded, ctx, base);
  const uint32_t result = Word(base, call);
  if (!gtav::online::Active() || Word(base, result) || !*Host(base, name)) return;
  if (gtav::script::Call(ctx, base, g_does_anim_dict_exist, {name}) & 0xFF) return;
  Put(Host(base, result), 1);
  Mark(base, result, 4);
  if (const auto [it, first] = g_missing.emplace(reinterpret_cast<const char*>(Host(base, name))); first)
    REXLOG_INFO("[online] animations {} are not on the discs: the script goes on without them", *it);
}

}  // namespace

namespace gtav::online {

void InstallContent() {
  auto* dispatcher = rex::system::kernel_state()->function_dispatcher();
  g_does_anim_dict_exist = dispatcher->GetFunction(kDoesAnimDictExist);
  g_has_anim_dict_loaded = dispatcher->GetFunction(kHasAnimDictLoaded);
  dispatcher->SetFunction(kHasAnimDictLoaded, &HasAnimDictLoaded);
}

}  // namespace gtav::online
