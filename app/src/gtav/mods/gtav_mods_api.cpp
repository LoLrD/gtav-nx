#include "gtav_mods_host.h"

#include "../../game_menu.h"
#include "../gtav_guest.h"
#include "../menu/switch_buttons.h"

#include "gtav_mods_libraries.inc"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/runtime.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/windowed_app_context.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string_view>

REX_EXTERN(__imp__sub_82918F28);

REXCVAR_DECLARE(bool, gtav_mods_test);

namespace gtav::mods {

namespace {

using guest::Get;
using guest::Host;
using guest::Put;

constexpr uint32_t kDenied[] = {
#include "gtav_mods_denied.inc"
};

constexpr const char* kPassivePrefixes[] = {
    "GET_",      "IS_",       "HAS_",      "DOES_",         "DID_",    "ARE_",
    "CAN_",      "DRAW_",     "BEGIN_",    "END_",          "ADD_TEXT_", "SET_TEXT_",
    "REQUEST_",  "PLAY_SOUND", "HIDE_",    "DISPLAY_",      "STAT_GET_", "TIMER",
    "WORLD3D_",  "BUSYSPINNER_", "PRELOAD_",
    "CREATE_CAM",            "DESTROY_CAM",         "DESTROY_ALL_CAMS",       "RENDER_SCRIPT_CAMS",
    "SET_CAM_",              "ATTACH_CAM_",         "DETACH_CAM",             "POINT_CAM_",
    "STOP_CAM_",             "SHAKE_CAM",           "ADD_CAM_SPLINE_",        "PLAY_CAM_ANIM",
    "SET_GAMEPLAY_CAM_",     "SHAKE_GAMEPLAY_CAM",  "STOP_GAMEPLAY_CAM_",     "SET_FOLLOW_PED_CAM_",
    "SET_FOLLOW_VEHICLE_CAM_", "SET_FIRST_PERSON_AIM_CAM_"};
constexpr const char* kPassiveCommands[] = {"DISABLE_CONTROL_ACTION", "DISABLE_ALL_CONTROL_ACTIONS",
                                            "SET_MODEL_AS_NO_LONGER_NEEDED", "TO_FLOAT", "VDIST", "VDIST2",
                                            "PLAYER_ID", "PLAYER_PED_ID"};
constexpr const char* kPassiveOnHero = "SET_PED_DESIRED_HEADING";

constexpr uint32_t kCommandTable = 0x83DDCD08, kCommandBuckets = 256;
constexpr uint32_t kNodeHandlers = 4, kNodeCount = 32, kNodeHashes = 36;

constexpr uint32_t kCallCount = 4, kCallArguments = 8, kCallVectors = 12, kVectorTargets = 16, kVectorValues = 32;
constexpr uint32_t kCallBytes = 2048, kResult = 96, kArguments = 112, kReferences = 256, kStrings = 512;
constexpr uint32_t kMostArguments = 32, kMostReferences = 16, kMostVectors = 4;
constexpr uint32_t kTextRing = 256 * 1024;
constexpr uint32_t kGuestFrom = 0x40000000, kGuestTo = 0xF0000000;

constexpr uint32_t kPeds = 0x83AAC7DC, kVehicles = 0x83BC9D18, kObjects = 0x83A83E4C;
constexpr uint32_t kMostEntities = 8192;

constexpr uint32_t kLeftTrigger = 0x10000, kRightTrigger = 0x20000;
constexpr uint8_t kTriggerHeld = 128;

constexpr const char* kReference = "gtav.ref";
constexpr const char* kProxies = "gtav.proxies";
constexpr const char* kShared = "gtav.shared";

constexpr const char* kNamespaces[] = {
    "PLAYER",     "ENTITY",   "PED",      "VEHICLE",       "OBJECT",     "AI",        "GAMEPLAY",  "MISC",
    "AUDIO",      "CUTSCENE", "INTERIOR", "CAM",           "WEAPON",     "ITEMSET",   "STREAMING", "SCRIPT",
    "UI",         "HUD",      "GRAPHICS", "STATS",         "BRAIN",      "MOBILE",    "APP",       "TIME",
    "CLOCK",      "PATHFIND", "CONTROLS", "PAD",           "DATAFILE",   "FIRE",      "DECISIONEVENT", "EVENT",
    "ZONE",       "ROPE",     "PHYSICS",  "WATER",         "WORLDPROBE", "SHAPETEST", "NETWORK",   "SYSTEM",
    "DECORATOR",  "SOCIALCLUB", "DLC",    "DLC1",          "DLC2",       "TASK",      "MONEY"};

struct Reference {
  uint32_t words[4];
};

struct Command {
  PPCFunc* function = nullptr;
  bool denied = false, passive = false, passive_on_hero = false;
};

struct Stored {
  char type = 's';
  std::string text;
};

struct Store {
  std::unordered_map<std::string, Stored> values;
  bool dirty = false;
};

constexpr size_t kMostKeys = 256, kLongestKey = 128, kLongestValue = 4096;

std::unordered_map<std::string, Store> g_stores;
std::unordered_map<std::string, bool> g_keys;
uint32_t g_text_ring = 0, g_text_at = 0;

uint32_t Joaat(std::string_view s) {
  uint32_t h = 0;
  for (char c : s) {
    h += uint8_t(std::tolower(uint8_t(c)));
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

std::string Lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return text;
}

uint32_t Read(uint32_t at) { return Get(Host(g_host.base, at)); }
void Write(uint32_t at, uint32_t value) { Put(Host(g_host.base, at), value); }
bool IsGuest(uint32_t at) { return at >= kGuestFrom && at < kGuestTo; }

uint32_t HandlerOf(uint32_t hash) {
  for (uint32_t node = Read(kCommandTable + 4 * (hash % kCommandBuckets)); node; node = Read(node))
    for (uint32_t i = 0, count = Read(node + kNodeCount); i < count; ++i)
      if (Read(node + kNodeHashes + 4 * i) == hash) return Read(node + kNodeHandlers + 4 * i);
  return 0;
}

bool Passive(std::string_view name) {
  return std::any_of(std::begin(kPassivePrefixes), std::end(kPassivePrefixes),
                     [&](std::string_view prefix) { return name.starts_with(prefix); }) ||
         std::any_of(std::begin(kPassiveCommands), std::end(kPassiveCommands),
                     [&](std::string_view command) { return name == command; });
}

uint32_t GuestText(const char* text, size_t length) {
  if (!g_text_ring) g_text_ring = rex::system::kernel_memory()->SystemHeapAlloc(kTextRing, 16);
  const uint32_t size = uint32_t(length + 16) & ~15u;
  if (g_text_at + size > kTextRing) g_text_at = 0;
  const uint32_t at = g_text_ring + g_text_at;
  std::memcpy(Host(g_host.base, at), text, length);
  Host(g_host.base, at)[length] = 0;
  g_text_at += size;
  return at;
}

std::string TextOf(uint32_t at) {
  if (!IsGuest(at)) return {};
  const char* text = reinterpret_cast<const char*>(Host(g_host.base, at));
  return std::string(text, strnlen(text, kLongestValue));
}

void CopyVectors(uint32_t call) {
  const uint32_t count = std::min(Read(call + kCallVectors), kMostVectors);
  for (uint32_t i = 0; i < count; ++i)
    for (uint32_t k = 0; k < 3; ++k)
      Write(Read(call + kVectorTargets + 4 * i) + 4 * k, Read(call + kVectorValues + 16 * i + 4 * k));
}

uint32_t Word(lua_State* lua, int at, const char* name, uint32_t call, uint32_t& references,
              std::array<Reference*, kMostReferences>& used) {
  switch (lua_type(lua, at)) {
    case LUA_TNIL:
      return 0;
    case LUA_TBOOLEAN:
      return uint32_t(lua_toboolean(lua, at));
    case LUA_TNUMBER:
      return lua_isinteger(lua, at) ? uint32_t(lua_tointeger(lua, at))
                                    : std::bit_cast<uint32_t>(float(lua_tonumber(lua, at)));
    case LUA_TSTRING: {
      size_t length = 0;
      const char* text = lua_tolstring(lua, at, &length);
      if (length > kLongestValue) return uint32_t(luaL_error(lua, "%s: argument %d is too long", name, at));
      return GuestText(text, length);
    }
    case LUA_TUSERDATA: {
      auto* reference = static_cast<Reference*>(luaL_testudata(lua, at, kReference));
      if (!reference) return uint32_t(luaL_error(lua, "%s: argument %d is not a native.ref", name, at));
      if (references == kMostReferences) return uint32_t(luaL_error(lua, "%s: too many native.ref arguments", name));
      const uint32_t place = call + kReferences + 16 * references;
      for (uint32_t k = 0; k < 4; ++k) Write(place + 4 * k, reference->words[k]);
      used[references++] = reference;
      return place;
    }
    default:
      return uint32_t(luaL_error(lua, "%s: argument %d: %s can't be passed", name, at, luaL_typename(lua, at)));
  }
}

int PushResult(lua_State* lua, char type, uint32_t result) {
  const uint32_t first = Read(result);
  switch (type) {
    case 'f':
      lua_pushnumber(lua, std::bit_cast<float>(first));
      return 1;
    case 'b':
      lua_pushboolean(lua, first != 0);
      return 1;
    case 's':
      lua_pushstring(lua, TextOf(first).c_str());
      return 1;
    case 'v':
      for (uint32_t k = 0; k < 3; ++k) lua_pushnumber(lua, std::bit_cast<float>(Read(result + 4 * k)));
      return 3;
    default:
      lua_pushinteger(lua, int32_t(first));
      return 1;
  }
}

int CallCommand(lua_State* lua) {
  const auto* command = static_cast<const Command*>(lua_touserdata(lua, lua_upvalueindex(1)));
  const char* name = lua_tostring(lua, lua_upvalueindex(2));
  const char type = *lua_tostring(lua, lua_upvalueindex(3));
  if (!g_host.ctx) return luaL_error(lua, "%s: game commands work only while mods run", name);
  if (!command->function) return luaL_error(lua, "%s: this version of the game has no such command", name);
  if (command->denied) return luaL_error(lua, "%s: this command is not open to mods", name);
  const uint32_t count = uint32_t(lua_gettop(lua));
  if (count > kMostArguments) return luaL_error(lua, "%s: more than %d arguments", name, int(kMostArguments));

  PPCContext& ctx = *g_host.ctx;
  const uint32_t caller = ctx.r1.u32, call = (caller - kCallBytes) & ~15u;
  std::array<Reference*, kMostReferences> used{};
  uint32_t references = 0;
  for (uint32_t i = 0; i < count; ++i)
    Write(call + kArguments + 4 * i, Word(lua, int(i) + 1, name, call, references, used));
  const bool passive = command->passive || (command->passive_on_hero && Read(call + kArguments) == g_host.hero);
  Write(call, call + kResult);
  Write(call + kCallCount, count);
  Write(call + kCallArguments, call + kArguments);
  Write(call + kCallVectors, 0);
  for (uint32_t k = 0; k < 4; ++k) Write(call + kResult + 4 * k, 0);

  ctx.r1.u64 = call;
  ctx.r3.u64 = call;
  BeginCommand(name);
  rex::ppc::CallGuest(command->function, ctx, g_host.base);
  EndCommand();
  ctx.r1.u64 = caller;
  if (!passive) g_host.changed_game = true;
  CopyVectors(call);
  for (uint32_t i = 0; i < references; ++i)
    for (uint32_t k = 0; k < 4; ++k) used[i]->words[k] = Read(call + kReferences + 16 * i + 4 * k);
  return PushResult(lua, type, call + kResult);
}

const Command* FindCommand(uint32_t hash, std::string_view name) {
  static std::unordered_map<uint32_t, Command> known;
  const auto [it, added] = known.try_emplace(hash);
  if (added) {
    if (const uint32_t handler = HandlerOf(hash)) it->second.function = rex::runtime::ResolveIndirectFunction(handler);
    it->second.denied = std::binary_search(std::begin(kDenied), std::end(kDenied), hash);
    it->second.passive = Passive(name);
    it->second.passive_on_hero = name == kPassiveOnHero;
  }
  return &it->second;
}

void PushCommand(lua_State* lua, int key, const char* type) {
  uint32_t hash = 0;
  if (lua_type(lua, key) == LUA_TNUMBER) {
    hash = uint32_t(lua_tointeger(lua, key));
    char name[16];
    std::snprintf(name, sizeof(name), "0x%08X", hash);
    lua_pushstring(lua, name);
  } else {
    hash = Joaat(luaL_checkstring(lua, key));
    lua_pushvalue(lua, key);
  }
  const Command* command = FindCommand(hash, lua_tostring(lua, -1));
  lua_pushlightuserdata(lua, const_cast<Command*>(command));
  lua_insert(lua, -2);
  lua_pushstring(lua, type);
  lua_pushcclosure(lua, CallCommand, 3);
}

int CommandOf(lua_State* lua) {
  PushCommand(lua, 2, lua_tostring(lua, lua_upvalueindex(1)));
  lua_pushvalue(lua, 2);
  lua_pushvalue(lua, -2);
  lua_rawset(lua, 1);
  return 1;
}

void RegisterCommands(lua_State* lua, const char* global, const char* type) {
  lua_newtable(lua);
  lua_newtable(lua);
  lua_pushstring(lua, type);
  lua_pushcclosure(lua, CommandOf, 1);
  lua_setfield(lua, -2, "__index");
  lua_setmetatable(lua, -2);
  lua_setglobal(lua, global);
}

template <char Type>
int CallByName(lua_State* lua) {
  constexpr char kType[] = {Type, 0};
  PushCommand(lua, 1, kType);
  lua_replace(lua, 1);
  lua_call(lua, lua_gettop(lua) - 1, LUA_MULTRET);
  return lua_gettop(lua);
}

int HashOf(lua_State* lua) {
  lua_pushinteger(lua, int32_t(Joaat(luaL_checkstring(lua, 1))));
  return 1;
}

int CommandExists(lua_State* lua) {
  const bool number = lua_type(lua, 1) == LUA_TNUMBER;
  const uint32_t hash = number ? uint32_t(lua_tointeger(lua, 1)) : Joaat(luaL_checkstring(lua, 1));
  const Command* command = FindCommand(hash, number ? "" : lua_tostring(lua, 1));
  lua_pushboolean(lua, command->function && !command->denied);
  return 1;
}

int NewReference(lua_State* lua) {
  const int given = std::min(lua_gettop(lua), 4);
  Reference value{};
  for (int i = 0; i < given; ++i) {
    if (lua_isinteger(lua, i + 1)) value.words[i] = uint32_t(lua_tointeger(lua, i + 1));
    else if (lua_isnumber(lua, i + 1)) value.words[i] = std::bit_cast<uint32_t>(float(lua_tonumber(lua, i + 1)));
    else value.words[i] = uint32_t(lua_toboolean(lua, i + 1));
  }
  *static_cast<Reference*>(lua_newuserdatauv(lua, sizeof(Reference), 0)) = value;
  luaL_setmetatable(lua, kReference);
  return 1;
}

const Reference& ReferenceAt(lua_State* lua) {
  return *static_cast<Reference*>(luaL_checkudata(lua, 1, kReference));
}

int ReferenceInt(lua_State* lua) {
  lua_pushinteger(lua, int32_t(ReferenceAt(lua).words[0]));
  return 1;
}

int ReferenceFloat(lua_State* lua) {
  lua_pushnumber(lua, std::bit_cast<float>(ReferenceAt(lua).words[0]));
  return 1;
}

int ReferenceBool(lua_State* lua) {
  lua_pushboolean(lua, ReferenceAt(lua).words[0] != 0);
  return 1;
}

int ReferenceVector(lua_State* lua) {
  const Reference& reference = ReferenceAt(lua);
  for (int k = 0; k < 3; ++k) lua_pushnumber(lua, std::bit_cast<float>(reference.words[k]));
  return 3;
}

uint32_t PadBit(lua_State* lua, int at) {
  using namespace rex::input;
  static const std::unordered_map<std::string, uint32_t> names = {
      {"a", X_INPUT_GAMEPAD_A},
      {"b", X_INPUT_GAMEPAD_B},
      {"x", X_INPUT_GAMEPAD_X},
      {"y", X_INPUT_GAMEPAD_Y},
      {"lb", X_INPUT_GAMEPAD_LEFT_SHOULDER},
      {"rb", X_INPUT_GAMEPAD_RIGHT_SHOULDER},
      {"lt", kLeftTrigger},
      {"rt", kRightTrigger},
      {"back", X_INPUT_GAMEPAD_BACK},
      {"view", X_INPUT_GAMEPAD_BACK},
      {"select", X_INPUT_GAMEPAD_BACK},
      {"start", X_INPUT_GAMEPAD_START},
      {"menu", X_INPUT_GAMEPAD_START},
      {"ls", X_INPUT_GAMEPAD_LEFT_THUMB},
      {"l3", X_INPUT_GAMEPAD_LEFT_THUMB},
      {"rs", X_INPUT_GAMEPAD_RIGHT_THUMB},
      {"r3", X_INPUT_GAMEPAD_RIGHT_THUMB},
      {"up", X_INPUT_GAMEPAD_DPAD_UP},
      {"down", X_INPUT_GAMEPAD_DPAD_DOWN},
      {"left", X_INPUT_GAMEPAD_DPAD_LEFT},
      {"right", X_INPUT_GAMEPAD_DPAD_RIGHT}};
  std::string name = Lower(luaL_checkstring(lua, at));
  std::erase_if(name, [](char c) { return c == ' ' || c == '_' || c == '-'; });
  if (name.starts_with("dpad")) name.erase(0, 4);
  if (name == "accept" || name == "cancel")
    return (name == "accept") != gtav::menu::SwapMenuAcceptCancel() ? X_INPUT_GAMEPAD_A : X_INPUT_GAMEPAD_B;
  const auto it = names.find(name);
  if (it == names.end()) return uint32_t(luaL_error(lua, "unknown pad button '%s'", lua_tostring(lua, at)));
  return it->second;
}

int PadDown(lua_State* lua) {
  lua_pushboolean(lua, (g_host.pad.buttons & PadBit(lua, 1)) != 0);
  return 1;
}

int PadPressed(lua_State* lua) {
  const uint32_t before = g_host.current ? g_host.current->pad_seen : g_host.pad.buttons;
  lua_pushboolean(lua, (g_host.pad.buttons & ~before & PadBit(lua, 1)) != 0);
  return 1;
}

int PadReleased(lua_State* lua) {
  const uint32_t before = g_host.current ? g_host.current->pad_seen : g_host.pad.buttons;
  lua_pushboolean(lua, (~g_host.pad.buttons & before & PadBit(lua, 1)) != 0);
  return 1;
}

int PadHide(lua_State* lua) {
  HideFromGame(PadBit(lua, 1));
  return 0;
}

int PadName(lua_State* lua) {
  using namespace rex::input;
  const bool by_position = gtav::menu::ButtonsByPosition();
  switch (PadBit(lua, 1)) {
    case X_INPUT_GAMEPAD_A: lua_pushstring(lua, by_position ? "B" : "A"); break;
    case X_INPUT_GAMEPAD_B: lua_pushstring(lua, by_position ? "A" : "B"); break;
    case X_INPUT_GAMEPAD_X: lua_pushstring(lua, by_position ? "Y" : "X"); break;
    case X_INPUT_GAMEPAD_Y: lua_pushstring(lua, by_position ? "X" : "Y"); break;
    case X_INPUT_GAMEPAD_LEFT_SHOULDER: lua_pushstring(lua, "L"); break;
    case X_INPUT_GAMEPAD_RIGHT_SHOULDER: lua_pushstring(lua, "R"); break;
    case kLeftTrigger: lua_pushstring(lua, "ZL"); break;
    case kRightTrigger: lua_pushstring(lua, "ZR"); break;
    case X_INPUT_GAMEPAD_BACK: lua_pushstring(lua, "-"); break;
    case X_INPUT_GAMEPAD_START: lua_pushstring(lua, "+"); break;
    default: lua_pushvalue(lua, 1);
  }
  return 1;
}

int PadStick(lua_State* lua) {
  const int first = Lower(luaL_checkstring(lua, 1)).starts_with("r") ? 2 : 0;
  lua_pushnumber(lua, g_host.pad.axes[first]);
  lua_pushnumber(lua, g_host.pad.axes[first + 1]);
  return 2;
}

int PadTrigger(lua_State* lua) {
  lua_pushnumber(lua, g_host.pad.axes[Lower(luaL_checkstring(lua, 1)).starts_with("r") ? 5 : 4]);
  return 1;
}

int PadConnected(lua_State* lua) {
  lua_pushboolean(lua, g_host.pad.connected);
  return 1;
}

bool KeyHeld(const std::string& name) {
  const auto it = g_keys.find(name);
  return it != g_keys.end() && it->second;
}

bool KeyHeldBefore(const std::string& name) {
  if (!g_host.current) return KeyHeld(name);
  const auto it = g_host.current->keys_seen.find(name);
  return it != g_host.current->keys_seen.end() && it->second;
}

int KeyDown(lua_State* lua) {
  lua_pushboolean(lua, KeyHeld(Lower(luaL_checkstring(lua, 1))));
  return 1;
}

int KeyPressed(lua_State* lua) {
  const std::string name = Lower(luaL_checkstring(lua, 1));
  lua_pushboolean(lua, KeyHeld(name) && !KeyHeldBefore(name));
  return 1;
}

int KeyReleased(lua_State* lua) {
  const std::string name = Lower(luaL_checkstring(lua, 1));
  lua_pushboolean(lua, !KeyHeld(name) && KeyHeldBefore(name));
  return 1;
}

int KeyAny(lua_State* lua) {
  lua_pushboolean(lua, std::any_of(g_keys.begin(), g_keys.end(), [](const auto& key) { return key.second; }));
  return 1;
}

int KeyInject(lua_State* lua) {
  if (!REXCVAR_GET(gtav_mods_test)) return luaL_error(lua, "key.inject works only in tests");
  g_keys[Lower(luaL_checkstring(lua, 1))] = lua_toboolean(lua, 2);
  return 0;
}

int MousePosition(lua_State* lua) {
  lua_pushnumber(lua, 0.5);
  lua_pushnumber(lua, 0.5);
  return 2;
}

int False(lua_State* lua) {
  lua_pushboolean(lua, 0);
  return 1;
}

int Zero(lua_State* lua) {
  lua_pushinteger(lua, 0);
  return 1;
}

int Nothing(lua_State*) { return 0; }

std::filesystem::path StorePath(const std::string& name) { return Folder() / "settings" / (name + ".txt"); }

std::string Escape(const std::string& text) {
  std::string out;
  for (char c : text) {
    if (c == '\\') out += "\\\\";
    else if (c == '\n') out += "\\n";
    else if (c == '\t') out += "\\t";
    else if (c == '\r') out += "\\r";
    else out += c;
  }
  return out;
}

std::string Unescape(const std::string& text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != '\\' || i + 1 == text.size()) {
      out += text[i];
      continue;
    }
    const char c = text[++i];
    out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
  }
  return out;
}

Store& OpenStore(const std::string& name) {
  const auto [it, added] = g_stores.try_emplace(name);
  if (!added) return it->second;
  std::ifstream file(StorePath(name), std::ios::binary);
  for (std::string line; std::getline(file, line) && it->second.values.size() < kMostKeys;) {
    const size_t key = line.find('\t');
    if (key == std::string::npos || key + 2 >= line.size() || line[key + 2] != '\t') continue;
    it->second.values[Unescape(line.substr(0, key))] = {line[key + 1], Unescape(line.substr(key + 3))};
  }
  return it->second;
}

std::string StoreOf(bool shared) { return shared || !g_host.current ? kSharedStore : g_host.current->store; }

template <bool Shared>
int StorageGet(lua_State* lua) {
  const Store& store = OpenStore(StoreOf(Shared));
  const auto it = store.values.find(luaL_checkstring(lua, 1));
  if (it == store.values.end()) {
    lua_settop(lua, 2);
    return 1;
  }
  const Stored& value = it->second;
  if (value.type == 'b') lua_pushboolean(lua, value.text == "1");
  else if (value.type == 'i') lua_pushinteger(lua, std::strtoll(value.text.c_str(), nullptr, 10));
  else if (value.type == 'n') lua_pushnumber(lua, std::strtod(value.text.c_str(), nullptr));
  else lua_pushlstring(lua, value.text.data(), value.text.size());
  return 1;
}

template <bool Shared>
int StorageSet(lua_State* lua) {
  const std::string key = luaL_checkstring(lua, 1);
  if (key.empty() || key.size() > kLongestKey) return luaL_error(lua, "storage: keys are 1-%d characters", int(kLongestKey));
  Store& store = OpenStore(StoreOf(Shared));
  Stored value;
  switch (lua_type(lua, 2)) {
    case LUA_TNIL:
    case LUA_TNONE:
      store.dirty |= store.values.erase(key) > 0;
      return 0;
    case LUA_TBOOLEAN:
      value = {'b', lua_toboolean(lua, 2) ? "1" : "0"};
      break;
    case LUA_TNUMBER:
      value = {lua_isinteger(lua, 2) ? 'i' : 'n', lua_tostring(lua, 2)};
      break;
    case LUA_TSTRING:
      value = {'s', lua_tostring(lua, 2)};
      break;
    default:
      return luaL_error(lua, "storage: values are strings, numbers or booleans");
  }
  if (value.text.size() > kLongestValue) return luaL_error(lua, "storage: values are at most %d bytes", int(kLongestValue));
  const auto it = store.values.find(key);
  if (it == store.values.end() && store.values.size() >= kMostKeys)
    return luaL_error(lua, "storage: at most %d keys", int(kMostKeys));
  if (it != store.values.end() && it->second.type == value.type && it->second.text == value.text) return 0;
  store.values[key] = std::move(value);
  store.dirty = true;
  return 0;
}

uint32_t HandleOf(uint32_t entity) {
  PPCContext& ctx = *g_host.ctx;
  const uint32_t caller = ctx.r1.u32;
  ctx.r1.u64 = (caller - kCallBytes) & ~15u;
  ctx.r3.u64 = entity;
  __imp__sub_82918F28(ctx, g_host.base);
  ctx.r1.u64 = caller;
  return ctx.r3.u32;
}

void AddEntity(lua_State* lua, uint32_t entity) {
  if (!IsGuest(entity)) return;
  const int32_t handle = int32_t(HandleOf(entity));
  if (handle == 0 || handle == -1) return;
  lua_pushinteger(lua, handle);
  lua_rawseti(lua, -2, lua_Integer(lua_rawlen(lua, -2)) + 1);
}

int WorldPeds(lua_State* lua) {
  if (!g_host.ctx) return luaL_error(lua, "world: only while mods run");
  lua_newtable(lua);
  const uint32_t pool = Read(kPeds);
  if (!IsGuest(pool)) return 1;
  const uint32_t peds = Read(pool), flags = Read(pool + 4), count = Read(pool + 8), size = Read(pool + 12);
  const uint32_t extra = Read(pool + 28), extra_from = Read(pool + 32);
  if (!IsGuest(flags) || count > kMostEntities) return 1;
  for (uint32_t i = 0; i < count; ++i)
    if (!(*Host(g_host.base, flags + i) & 0x80))
      AddEntity(lua, extra && i >= extra_from ? Read(extra + 4 * (i - extra_from)) : peds + size * i);
  return 1;
}

int WorldPool(lua_State* lua, uint32_t holder) {
  if (!g_host.ctx) return luaL_error(lua, "world: only while mods run");
  lua_newtable(lua);
  const uint32_t place = Read(holder), pool = IsGuest(place) ? Read(place) : 0;
  if (!IsGuest(pool)) return 1;
  const uint32_t slots = Read(pool), count = Read(pool + 4), size = Read(pool + 12);
  const uint32_t extra = Read(pool + 24), extra_from = Read(pool + 28), used = Read(pool + 48);
  if (!IsGuest(used) || count > kMostEntities) return 1;
  for (uint32_t i = 0; i < count; ++i) {
    if (!(Read(used + 4 * (i / 32)) >> (i % 32) & 1)) continue;
    const uint32_t slot = extra && i >= extra_from ? Read(extra + 4 * (i - extra_from)) : slots + size * i;
    if (IsGuest(slot)) AddEntity(lua, Read(slot));
  }
  return 1;
}

int WorldVehicles(lua_State* lua) { return WorldPool(lua, kVehicles); }
int WorldObjects(lua_State* lua) { return WorldPool(lua, kObjects); }

int GameFrame(lua_State* lua) {
  lua_pushinteger(lua, g_host.frame);
  return 1;
}

int GameTime(lua_State* lua) {
  lua_pushnumber(lua, NowMs());
  return 1;
}

int GamePlatform(lua_State* lua) {
#if REX_PLATFORM_SWITCH
  lua_pushliteral(lua, "switch");
#else
  lua_pushliteral(lua, "macos");
#endif
  return 1;
}

int GameScript(lua_State* lua) {
  lua_pushstring(lua, g_host.script.c_str());
  return 1;
}

int GameLanguage(lua_State* lua) {
  lua_pushstring(lua, LanguageCode());
  return 1;
}

int GameOpenMods(lua_State*) {
  rex::Runtime::instance()->app_context()->CallInUIThread([] { blur::OpenGameMenuExtraTab(); });
  return 0;
}

int GameApi(lua_State* lua) {
  lua_pushinteger(lua, kApiVersion);
  return 1;
}

const char* StatusName(Status status) {
  switch (status) {
    case Status::kRunning: return "running";
    case Status::kOff: return "off";
    case Status::kStopped: return "stopped";
    case Status::kCrashed: return "crashed";
    case Status::kBlocked: return "blocked";
    case Status::kFinished: return "finished";
  }
  return "";
}

int GameMods(lua_State* lua) {
  lua_createtable(lua, int(g_host.mods.size()), 0);
  int row = 0;
  for (const Mod& mod : g_host.mods) {
    lua_createtable(lua, 0, 6);
    const std::pair<const char*, const char*> fields[] = {{"id", mod.id.c_str()},
                                                          {"title", mod.title.c_str()},
                                                          {"version", mod.version.c_str()},
                                                          {"status", StatusName(StatusOf(mod))},
                                                          {"error", mod.error.c_str()}};
    for (const auto& [name, value] : fields) {
      lua_pushstring(lua, value);
      lua_setfield(lua, -2, name);
    }
    lua_pushnumber(lua, mod.average_ms);
    lua_setfield(lua, -2, "ms");
    lua_rawseti(lua, -2, ++row);
  }
  return 1;
}

int Wait(lua_State* lua) {
  const lua_Number ms = luaL_optnumber(lua, 1, 0.0);
  lua_settop(lua, 0);
  lua_pushnumber(lua, ms);
  return lua_yield(lua, 1);
}

int Log(lua_State* lua) {
  std::string line;
  for (int i = 1, count = lua_gettop(lua); i <= count; ++i) {
    if (i > 1) line += ' ';
    line += luaL_tolstring(lua, i, nullptr);
    lua_pop(lua, 1);
  }
  REXLOG_INFO("[mod {}] {}", g_host.current ? g_host.current->id : "?", line);
  return 0;
}

int ModId(lua_State* lua) {
  lua_pushstring(lua, g_host.current ? g_host.current->id.c_str() : "");
  return 1;
}

int LoadText(lua_State* lua) {
  const int given = lua_gettop(lua);
  lua_settop(lua, 4);
  lua_pushliteral(lua, "t");
  lua_replace(lua, 3);
  if (given < 4) {
    if (g_host.current && g_host.current->env_ref != LUA_NOREF)
      lua_rawgeti(lua, LUA_REGISTRYINDEX, g_host.current->env_ref);
    else
      PushEnvironment(lua);
    lua_replace(lua, 4);
  }
  lua_pushvalue(lua, lua_upvalueindex(1));
  lua_insert(lua, 1);
  lua_call(lua, 4, LUA_MULTRET);
  return lua_gettop(lua);
}

std::filesystem::path FindLibrary(const std::string& file) {
  std::vector<std::filesystem::path> folders;
  if (g_host.current && !g_host.current->folder.empty()) folders.push_back(g_host.current->folder);
  folders.push_back(Folder());
  for (const Mod& mod : g_host.mods)
    if (mod.enabled && !mod.folder.empty()) folders.push_back(mod.folder);
  for (const std::filesystem::path& folder : folders) {
    std::error_code error;
    const std::filesystem::path path = folder / "lib" / file;
    if (std::filesystem::is_regular_file(path, error)) return path;
  }
  return {};
}

int Require(lua_State* lua) {
  const std::string name = luaL_checkstring(lua, 1);
  const bool plain = std::all_of(name.begin(), name.end(), [](unsigned char c) { return std::isalnum(c) || c == '_' || c == '-'; });
  if (name.empty() || !plain) return luaL_error(lua, "require: bad library name '%s'", name.c_str());
  luaL_getsubtable(lua, LUA_REGISTRYINDEX, kLoadedLibraries);
  if (lua_getfield(lua, -1, name.c_str()) != LUA_TNIL) return 1;
  lua_pop(lua, 1);
  std::string code;
  if (const std::filesystem::path path = FindLibrary(name + ".lua"); !path.empty()) {
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    code = text.str();
  } else {
    const auto* library = std::find_if(std::begin(kLibraries), std::end(kLibraries), [&](const Library& l) { return name == l.name; });
    if (library == std::end(kLibraries)) return luaL_error(lua, "require: no library %s.lua", name.c_str());
    code.assign(reinterpret_cast<const char*>(library->data), library->size);
  }
  if (luaL_loadbufferx(lua, code.data(), code.size(), ("@lib/" + name + ".lua").c_str(), "t") != LUA_OK) return lua_error(lua);
  PushEnvironment(lua);
  lua_pushvalue(lua, -1);
  lua_setupvalue(lua, -3, 1);
  lua_insert(lua, -2);
  lua_call(lua, 0, 1);
  if (lua_isnil(lua, -1)) lua_pop(lua, 1);
  else lua_remove(lua, -2);
  lua_pushvalue(lua, -1);
  lua_setfield(lua, -3, name.c_str());
  return 1;
}

int NextOf(lua_State* lua) {
  lua_getglobal(lua, "next");
  lua_pushvalue(lua, lua_upvalueindex(1));
  lua_pushnil(lua);
  return 3;
}

void LockMetatable(lua_State* lua) {
  lua_pushboolean(lua, 0);
  lua_setfield(lua, -2, "__metatable");
}

void RegisterLibrary(lua_State* lua, const char* name, const luaL_Reg* functions) {
  lua_newtable(lua);
  luaL_setfuncs(lua, functions, 0);
  lua_setglobal(lua, name);
}

void RegisterReferences(lua_State* lua) {
  constexpr luaL_Reg kMethods[] = {{"int", ReferenceInt},
                                   {"float", ReferenceFloat},
                                   {"bool", ReferenceBool},
                                   {"vec", ReferenceVector},
                                   {nullptr, nullptr}};
  luaL_newmetatable(lua, kReference);
  lua_newtable(lua);
  luaL_setfuncs(lua, kMethods, 0);
  lua_setfield(lua, -2, "__index");
  LockMetatable(lua);
  lua_pop(lua, 1);
}

void RegisterInput(lua_State* lua) {
  constexpr luaL_Reg kPad[] = {{"down", PadDown},       {"pressed", PadPressed},     {"released", PadReleased},
                               {"stick", PadStick},     {"trigger", PadTrigger},     {"connected", PadConnected},
                               {"name", PadName},       {"hide", PadHide},         {nullptr, nullptr}};
  constexpr luaL_Reg kKeys[] = {{"down", KeyDown}, {"pressed", KeyPressed}, {"released", KeyReleased},
                                {"any", KeyAny},   {"inject", KeyInject},   {nullptr, nullptr}};
  constexpr luaL_Reg kMouse[] = {{"pos", MousePosition}, {"down", False},      {"pressed", False},
                                 {"released", False},    {"wheel", Zero},      {"release", Nothing},
                                 {"capture", Nothing},   {"is_free", False},   {nullptr, nullptr}};
  RegisterLibrary(lua, "pad", kPad);
  RegisterLibrary(lua, "key", kKeys);
  RegisterLibrary(lua, "mouse", kMouse);
}

}  // namespace

void RegisterApi(lua_State* lua) {
  for (const char* unsafe : {"dofile", "loadfile", "collectgarbage"}) {
    lua_pushnil(lua);
    lua_setglobal(lua, unsafe);
  }
  lua_getglobal(lua, "load");
  lua_pushcclosure(lua, LoadText, 1);
  lua_setglobal(lua, "load");
  lua_newtable(lua);
  lua_setfield(lua, LUA_REGISTRYINDEX, kShared);
  lua_pushliteral(lua, "");
  lua_getmetatable(lua, -1);
  LockMetatable(lua);
  lua_pop(lua, 2);

  RegisterReferences(lua);
  RegisterCommands(lua, "N", "i");
  RegisterCommands(lua, "Nf", "f");
  RegisterCommands(lua, "Nb", "b");
  RegisterCommands(lua, "Nv", "v");
  RegisterCommands(lua, "Ns", "s");
  for (const char* name : kNamespaces) RegisterCommands(lua, name, "i");
  RegisterInput(lua);

  constexpr luaL_Reg kNative[] = {{"call", CallByName<'i'>},  {"callf", CallByName<'f'>}, {"callb", CallByName<'b'>},
                                  {"callv", CallByName<'v'>}, {"calls", CallByName<'s'>}, {"hash", HashOf},
                                  {"exists", CommandExists},  {"ref", NewReference},      {nullptr, nullptr}};
  constexpr luaL_Reg kStorage[] = {{"get", StorageGet<false>},
                                   {"set", StorageSet<false>},
                                   {"get_shared", StorageGet<true>},
                                   {"set_shared", StorageSet<true>},
                                   {nullptr, nullptr}};
  constexpr luaL_Reg kWorld[] = {{"peds", WorldPeds}, {"vehicles", WorldVehicles}, {"objects", WorldObjects}, {nullptr, nullptr}};
  constexpr luaL_Reg kGame[] = {{"frame", GameFrame}, {"time", GameTime}, {"platform", GamePlatform},
                                {"script", GameScript}, {"host", GameScript}, {"api", GameApi},   {"mods", GameMods},
                                {"language", GameLanguage}, {"open_mods", GameOpenMods}, {nullptr, nullptr}};
  constexpr luaL_Reg kSound[] = {{"play", Zero},   {"stop", Nothing}, {"playing", False},
                                 {"volume", Zero}, {"length", Zero},  {nullptr, nullptr}};
  RegisterLibrary(lua, "native", kNative);
  RegisterLibrary(lua, "storage", kStorage);
  RegisterLibrary(lua, "world", kWorld);
  RegisterLibrary(lua, "game", kGame);
  RegisterLibrary(lua, "sound", kSound);
  lua_register(lua, "wait", Wait);
  lua_register(lua, "WAIT", Wait);
  lua_register(lua, "log", Log);
  lua_register(lua, "print", Log);
  lua_register(lua, "joaat", HashOf);
  lua_register(lua, "script_name", ModId);
  lua_register(lua, "require", Require);
}

void MakeProxies(lua_State* lua) {
  lua_newtable(lua);
  const int proxies = lua_gettop(lua);
  lua_pushglobaltable(lua);
  const int globals = lua_gettop(lua);
  lua_pushnil(lua);
  while (lua_next(lua, globals)) {
    if (lua_type(lua, -2) == LUA_TSTRING && lua_istable(lua, -1) && !lua_rawequal(lua, -1, globals)) {
      const int table = lua_gettop(lua);
      lua_pushvalue(lua, table - 1);
      lua_newtable(lua);
      lua_pushvalue(lua, table);
      lua_setfield(lua, -2, "__index");
      lua_pushvalue(lua, table);
      lua_pushcclosure(lua, NextOf, 1);
      lua_setfield(lua, -2, "__pairs");
      LockMetatable(lua);
      lua_rawset(lua, proxies);
    }
    lua_pop(lua, 1);
  }
  lua_pop(lua, 1);
  lua_setfield(lua, LUA_REGISTRYINDEX, kProxies);
}

void PushEnvironment(lua_State* lua) {
  lua_newtable(lua);
  const int environment = lua_gettop(lua);
  lua_getfield(lua, LUA_REGISTRYINDEX, kProxies);
  lua_pushnil(lua);
  while (lua_next(lua, environment + 1)) {
    lua_pushvalue(lua, -2);
    lua_newtable(lua);
    lua_pushvalue(lua, -3);
    lua_setmetatable(lua, -2);
    lua_rawset(lua, environment);
    lua_pop(lua, 1);
  }
  lua_pop(lua, 1);
  lua_newtable(lua);
  lua_pushglobaltable(lua);
  lua_setfield(lua, -2, "__index");
  LockMetatable(lua);
  lua_setmetatable(lua, environment);
  lua_pushvalue(lua, environment);
  lua_setfield(lua, environment, "_G");
  lua_getfield(lua, LUA_REGISTRYINDEX, kShared);
  lua_setfield(lua, environment, "shared");
}

void ReadPad() {
  auto* input = static_cast<rex::input::InputSystem*>(rex::Runtime::instance()->input_system());
  rex::input::X_INPUT_STATE state{};
  g_host.pad = {};
  if (rex::ui::GameInputBlocked() || input->GetState(0, &state) != rex::X_RESULT(0)) return;
  const auto& pad = state.gamepad;
  const auto axis = [](int16_t value) { return std::max(-1.0f, float(value) / 32767.0f); };
  g_host.pad.connected = true;
  g_host.pad.buttons = uint32_t(uint16_t(pad.buttons)) | (pad.left_trigger >= kTriggerHeld ? kLeftTrigger : 0) |
                       (pad.right_trigger >= kTriggerHeld ? kRightTrigger : 0);
  g_host.pad.axes[0] = axis(pad.thumb_lx), g_host.pad.axes[1] = axis(pad.thumb_ly);
  g_host.pad.axes[2] = axis(pad.thumb_rx), g_host.pad.axes[3] = axis(pad.thumb_ry);
  g_host.pad.axes[4] = float(pad.left_trigger) / 255.0f, g_host.pad.axes[5] = float(pad.right_trigger) / 255.0f;
}

void SeeInput(Mod& mod) {
  mod.pad_seen = g_host.pad.buttons;
  mod.keys_seen = g_keys;
}

std::string StoredText(const std::string& store, const std::string& key) {
  const Store& opened = OpenStore(store);
  const auto it = opened.values.find(key);
  return it == opened.values.end() ? std::string() : it->second.text;
}

void StoreText(const std::string& store, const std::string& key, const std::string& value) {
  Store& opened = OpenStore(store);
  opened.values[key] = {'s', value};
  opened.dirty = true;
}

void SaveStores() {
  for (auto& [name, store] : g_stores) {
    if (!store.dirty) continue;
    store.dirty = false;
    std::error_code error;
    const std::filesystem::path path = StorePath(name), fresh = path.string() + ".new";
    std::filesystem::create_directories(path.parent_path(), error);
    {
      std::ofstream file(fresh, std::ios::binary | std::ios::trunc);
      for (const auto& [key, value] : store.values) file << Escape(key) << '\t' << value.type << '\t' << Escape(value.text) << '\n';
    }
    std::filesystem::remove(path, error);
    std::filesystem::rename(fresh, path, error);
    if (error) REXLOG_WARN("[mods] settings not saved to {}: {}", path.string(), error.message());
  }
}

}  // namespace gtav::mods
