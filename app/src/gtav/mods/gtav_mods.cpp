#include "gtav_mods_host.h"

#include "../../game_menu.h"
#include "../gtav_cheats.h"
#include "../gtav_guest.h"
#include "../gtav_script_call.h"
#include "../menu/game_menu.h"
#include "../online/online.h"
#include "gtav_mods_text.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/input/input.h>
#include <rex/logging.h>
#include <rex/platform.h>
#include <rex/system/kernel_state.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <mutex>
#include <sstream>
#include <utility>

#if !REX_PLATFORM_SWITCH
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

REXCVAR_DEFINE_BOOL(gtav_mods, true, "GTAV", "Run the Lua mods of the scripts folder (docs/scripting.md)");
REXCVAR_DEFINE_STRING(gtav_mods_folder, "scripts", "GTAV", "The folder of the Lua mods; a relative path is next to the game");
REXCVAR_DEFINE_INT32(gtav_mods_memory_mb, 16, "GTAV", "The memory all Lua mods together may take; a mod that goes over is stopped");
REXCVAR_DEFINE_STRING(gtav_mods_hosts,
                      "main_persistent,main,freemode,player_controller,cellphone_controller,stats_controller,"
                      "friends_controller,comms_controller,building_controller,vehicle_gen_controller,shop_controller,"
                      "achievement_controller,selector,cheat_controller",
                      "GTAV", "The game's scripts the Lua mods may run inside: what a mod makes lives as long as the script");
REXCVAR_DEFINE_BOOL(gtav_mods_test, false, "GTAV", "Tests of the Lua mods: key.inject presses keys for them");

REX_EXTERN(__imp__sub_82CEBF10);
REX_EXTERN(__imp__sub_82CEBF48);
REX_EXTERN(__imp__sub_82CE9CA8);

namespace rex::kernel::xam {
extern void (*g_after_input_state)(uint32_t user, void* state);
}

namespace gtav::mods {

Host g_host;

namespace {

namespace fs = std::filesystem;
using guest::Get;

constexpr uint32_t kGameFrames = 0x83DDDBEC;
constexpr uint32_t kScriptQuietFrames = 60;
constexpr double kLongestRunMs = 1000.0;
constexpr int kWatchEvery = 100000;
constexpr double kSaveEveryMs = 1000.0;
constexpr double kAnsweredByMs = 500.0;
constexpr size_t kMostMods = 64, kMostThreads = 4096, kNoticeBytes = 98;

struct Asked {
  Request request;
  std::string id, value;
  double at = 0.0;
};

struct ScriptPick {
  uint32_t thread = 0, seen_at = 0;
  std::unordered_map<uint32_t, bool> allowed;
};

struct CrashGuard {
  char text[256];
};

ScriptPick g_pick;
uint32_t g_ran_at = ~0u;
size_t g_memory = 0;
bool g_memory_limited = false, g_resting = false;
double g_saved_at = 0.0;
std::vector<std::string> g_notices;
std::vector<std::string> g_off;
std::vector<std::pair<std::string, std::string>> g_crashed;
std::mutex g_asked_mutex, g_list_mutex, g_files_mutex;
std::atomic<bool> g_started{false};
std::atomic<uint32_t> g_shortcuts_left{0}, g_shortcuts_right{0}, g_hide{0};
void (*g_next_input)(uint32_t user, void* state) = nullptr;
std::vector<Asked> g_asked;
std::vector<ModInfo> g_list;
CrashGuard g_own_guard{};
CrashGuard* g_guard = &g_own_guard;
std::string g_guard_path;
const char* g_flight_mod = nullptr;
const char* g_flight_command = nullptr;

std::string Trim(const std::string& text) {
  const size_t first = text.find_first_not_of(" \t\r\n"), last = text.find_last_not_of(" \t\r\n");
  return first == std::string::npos ? std::string() : text.substr(first, last - first + 1);
}

std::vector<std::string> Split(const std::string& text) {
  std::vector<std::string> parts;
  std::stringstream list(text);
  for (std::string part; std::getline(list, part, ',');)
    if (!(part = Trim(part)).empty()) parts.push_back(part);
  return parts;
}

std::vector<std::pair<std::string, std::string>> ReadIni(const fs::path& path) {
  std::vector<std::pair<std::string, std::string>> lines;
  std::ifstream file(path);
  for (std::string line; std::getline(file, line);) {
    line = Trim(line);
    const size_t equals = line.find('=');
    if (line.empty() || std::strchr("#;[", line[0]) || equals == std::string::npos) continue;
    lines.emplace_back(Trim(line.substr(0, equals)), Trim(line.substr(equals + 1)));
  }
  return lines;
}

std::string ReadText(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  std::stringstream text;
  text << file.rdbuf();
  return text.str();
}

void* Allocate(void*, void* block, size_t old_size, size_t size) {
  const size_t old = block ? old_size : 0;
  if (!size) {
    std::free(block);
    g_memory -= old;
    return nullptr;
  }
  if (g_memory_limited && size > old && g_memory - old + size > size_t(REXCVAR_GET(gtav_mods_memory_mb)) << 20) return nullptr;
  void* const grown = std::realloc(block, size);
  if (grown) g_memory = g_memory - old + size;
  return grown;
}

int Panic(lua_State* lua) {
  REXLOG_ERROR("[mods] Lua error outside a mod: {}", FirstLine(lua_tostring(lua, -1)));
  return 0;
}

void Watch(lua_State* lua, lua_Debug*) {
  if (NowMs() - g_host.resumed_at > kLongestRunMs) luaL_error(lua, "ran for over a second without wait()");
}

template <class Body>
auto Limited(Body&& body) {
  g_host.resumed_at = NowMs();
  g_memory_limited = true;
  auto result = body();
  g_memory_limited = false;
  return result;
}

void Notice(const Mod& mod, ModText text) {
  g_notices.push_back("~r~" + (mod.title.empty() ? mod.id : mod.title) + "~s~: " + TextOf(text, blur::GameMenuLanguageRow()));
}

void PostNotice(const std::string& text) {
  if (luaL_loadstring(g_host.lua,
                      "local text = ... N.BEGIN_TEXT_COMMAND_THEFEED_POST('STRING') "
                      "for _, part in ipairs(text) do N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(part) end "
                      "N.END_TEXT_COMMAND_THEFEED_POST_TICKER(true, true)") != LUA_OK) {
    lua_pop(g_host.lua, 1);
    return;
  }
  lua_newtable(g_host.lua);
  lua_Integer count = 0;
  for (size_t at = 0; at < text.size();) {
    size_t size = std::min(kNoticeBytes, text.size() - at);
    while (at + size < text.size() && (uint8_t(text[at + size]) & 0xC0) == 0x80) --size;
    lua_pushlstring(g_host.lua, text.data() + at, size);
    lua_rawseti(g_host.lua, -2, ++count);
    at += size;
  }
  if (Limited([] { return lua_pcall(g_host.lua, 1, 0, 0); }) != LUA_OK) {
    REXLOG_WARN("[mods] notice not shown: {}", FirstLine(lua_tostring(g_host.lua, -1)));
    lua_pop(g_host.lua, 1);
  }
}

void CallLibraries(const char* function, const std::string* id) {
  lua_State* const lua = g_host.lua;
  luaL_getsubtable(lua, LUA_REGISTRYINDEX, kLoadedLibraries);
  lua_pushnil(lua);
  while (lua_next(lua, -2)) {
    if (lua_istable(lua, -1) && lua_getfield(lua, -1, function) == LUA_TFUNCTION) {
      if (id) lua_pushstring(lua, id->c_str());
      if (Limited([&] { return lua_pcall(lua, id ? 1 : 0, 0, 0); }) != LUA_OK) {
        REXLOG_ERROR("[mods] library {}: {}", function, FirstLine(lua_tostring(lua, -1)));
        lua_pop(lua, 1);
      }
      lua_pop(lua, 1);
    } else {
      lua_pop(lua, lua_istable(lua, -2) ? 2 : 1);
    }
  }
  lua_pop(lua, 1);
}

void CallOnStop(Mod& mod) {
  if (mod.stopped || mod.env_ref == LUA_NOREF) return;
  mod.stopped = true;
  lua_State* const lua = g_host.lua;
  lua_rawgeti(lua, LUA_REGISTRYINDEX, mod.env_ref);
  if (lua_getfield(lua, -1, "on_stop") != LUA_TFUNCTION) {
    lua_pop(lua, 2);
    return;
  }
  Mod* const outer = std::exchange(g_host.current, &mod);
  if (Limited([&] { return lua_pcall(lua, 0, 0, 0); }) != LUA_OK) {
    REXLOG_WARN("[mod {}] on_stop: {}", mod.id, FirstLine(lua_tostring(lua, -1)));
    lua_pop(lua, 1);
  }
  g_host.current = outer;
  lua_pop(lua, 1);
}

void Unload(Mod& mod) {
  if (mod.env_ref == LUA_NOREF) return;
  CallOnStop(mod);
  CallLibraries("__script_unloaded", &mod.id);
  luaL_unref(g_host.lua, LUA_REGISTRYINDEX, mod.thread_ref);
  luaL_unref(g_host.lua, LUA_REGISTRYINDEX, mod.env_ref);
  mod.thread_ref = mod.env_ref = LUA_NOREF;
  mod.thread = nullptr;
  mod.dead = true;
}

void Fail(Mod& mod) {
  const char* const message = lua_tostring(mod.thread, -1);
  mod.error = FirstLine(message, kLongestError);
  luaL_traceback(g_host.lua, mod.thread, message, 0);
  REXLOG_ERROR("[mod {}] stopped: {}", mod.id, lua_tostring(g_host.lua, -1));
  lua_pop(g_host.lua, 1);
  mod.dead = true;
  Notice(mod, ModText::kNoticeError);
  CallOnStop(mod);
}

void ReadModIni(Mod& mod) {
  mod.title = mod.store;
  if (mod.folder.empty()) return;
  std::string title, description;
  const std::string language = std::string(".") + LanguageCode();
  for (const auto& [key, value] : ReadIni(mod.folder / "mod.ini")) {
    if (value.empty()) continue;
    if (key == "name") mod.title = value;
    else if (key == "name" + language) title = value;
    else if (key == "version") mod.version = value;
    else if (key == "description") mod.description = value;
    else if (key == "description" + language) description = value;
    else if (key == "api") mod.api = std::atoi(value.c_str());
    else if (key == "requires") mod.needs = Split(value);
  }
  if (!title.empty()) mod.title = title;
  if (!description.empty()) mod.description = description;
}

fs::path EntryOf(const fs::path& folder) {
  std::vector<std::string> names = {"main.lua", folder.filename().string() + ".lua"};
  for (const auto& [key, value] : ReadIni(folder / "mod.ini"))
    if (key == "main" && fs::path(value).filename() == value) names.insert(names.begin(), value);
  std::error_code error;
  for (const std::string& name : names)
    if (fs::is_regular_file(folder / name, error)) return folder / name;
  return {};
}

bool OwnFolder(const std::string& name) {
  return name.starts_with('.') || name == "lib" || name == "sounds" || name == "settings" || name == "types";
}

std::vector<Mod> FindMods() {
  std::vector<Mod> mods;
  std::error_code error;
  for (const fs::directory_entry& item : fs::directory_iterator(Folder(), error)) {
    const std::string name = item.path().filename().string();
    Mod mod;
    mod.id = name;
    if (item.is_directory(error)) {
      if (OwnFolder(name)) continue;
      mod.store = name;
      mod.folder = item.path();
      mod.entry = EntryOf(item.path());
    } else if (item.path().extension() == ".lua" && !name.starts_with('.')) {
      mod.store = item.path().stem().string();
      mod.entry = item.path();
    }
    if (!mod.entry.empty() && mods.size() < kMostMods) mods.push_back(std::move(mod));
  }
  std::sort(mods.begin(), mods.end(), [](const Mod& a, const Mod& b) { return a.id < b.id; });
  return mods;
}

void ReadLists() {
  std::lock_guard lock(g_files_mutex);
  g_off.clear();
  g_crashed.clear();
  for (const auto& [id, value] : ReadIni(Folder() / "mods.ini"))
    if (value == "off") g_off.push_back(id);
  for (const auto& [id, command] : ReadIni(Folder() / "crashed.ini")) g_crashed.emplace_back(id, command);
}

void WriteOff() {
  std::ofstream file(Folder() / "mods.ini", std::ios::trunc);
  for (const std::string& id : g_off) file << id << " = off\n";
}

void WriteCrashed() {
  std::ofstream file(Folder() / "crashed.ini", std::ios::trunc);
  for (const auto& [id, command] : g_crashed) file << id << " = " << command << '\n';
}

const Mod* FindNeeded(const std::vector<Mod>& mods, const std::string& name) {
  const auto it = std::find_if(mods.begin(), mods.end(), [&](const Mod& mod) { return mod.id == name || mod.store == name; });
  return it == mods.end() ? nullptr : &*it;
}

void OrderByNeeds(std::vector<Mod>& mods) {
  std::vector<Mod> ordered;
  while (!mods.empty()) {
    auto next = std::find_if(mods.begin(), mods.end(), [&](const Mod& mod) {
      return std::none_of(mod.needs.begin(), mod.needs.end(), [&](const std::string& name) {
        const Mod* needed = FindNeeded(mods, name);
        return needed && needed != &mod;
      });
    });
    if (next == mods.end()) next = mods.begin();
    ordered.push_back(std::move(*next));
    mods.erase(next);
  }
  mods = std::move(ordered);
}

void BlockMods(std::vector<Mod>& mods) {
  for (Mod& mod : mods) {
    if (mod.api > kApiVersion) mod.blocked = "api " + std::to_string(mod.api);
    for (const std::string& name : mod.needs) {
      const Mod* needed = FindNeeded(mods, name);
      if (!needed || !needed->enabled || needed->crashed || !needed->blocked.empty()) mod.blocked = needed ? needed->title : name;
    }
  }
}

bool MayRun(const Mod& mod) { return mod.enabled && !mod.crashed && mod.blocked.empty(); }

void ReadStates(std::vector<Mod>& mods) {
  std::lock_guard lock(g_files_mutex);
  for (Mod& mod : mods) {
    mod.enabled = std::find(g_off.begin(), g_off.end(), mod.id) == g_off.end();
    const auto crash = std::find_if(g_crashed.begin(), g_crashed.end(), [&](const auto& c) { return c.first == mod.id; });
    mod.crashed = crash != g_crashed.end();
    if (mod.crashed) mod.error = crash->second;
    mod.blocked.clear();
  }
  BlockMods(mods);
}

std::vector<Mod> ReadMods() {
  ReadLists();
  std::vector<Mod> mods = FindMods();
  for (Mod& mod : mods) ReadModIni(mod);
  OrderByNeeds(mods);
  ReadStates(mods);
  return mods;
}

void Load(Mod& mod) {
  mod.dead = true;
  mod.stopped = mod.started = mod.ticks = false;
  if (!mod.crashed) mod.error.clear();
  if (!MayRun(mod)) return;
  lua_State* const lua = g_host.lua;
  mod.thread = lua_newthread(lua);
  mod.thread_ref = luaL_ref(lua, LUA_REGISTRYINDEX);
  PushEnvironment(lua);
  mod.env_ref = luaL_ref(lua, LUA_REGISTRYINDEX);
  mod.wake = 0.0;
  mod.waiting = true;
  SeeInput(mod);
  const std::string code = ReadText(mod.entry);
  const std::string name = "@" + (mod.folder.empty() ? mod.id : mod.id + "/" + mod.entry.filename().string());
  if (luaL_loadbufferx(mod.thread, code.data(), code.size(), name.c_str(), "t") != LUA_OK) {
    Fail(mod);
    return;
  }
  lua_rawgeti(mod.thread, LUA_REGISTRYINDEX, mod.env_ref);
  lua_setupvalue(mod.thread, -2, 1);
  mod.dead = false;
  REXLOG_INFO("[mod {}] loaded", mod.id);
}

void LoadAll() {
  g_resting = false;
  for (Mod& mod : g_host.mods) Unload(mod);
  lua_pushnil(g_host.lua);
  lua_setfield(g_host.lua, LUA_REGISTRYINDEX, kLoadedLibraries);
  lua_gc(g_host.lua, LUA_GCCOLLECT);
  g_host.mods = ReadMods();
  for (Mod& mod : g_host.mods) Load(mod);
  REXLOG_INFO("[mods] {} found in {}, {} KB", g_host.mods.size(), Folder().string(), g_memory >> 10);
}

void LoadChanged() {
  std::vector<bool> ran;
  for (const Mod& mod : g_host.mods) ran.push_back(MayRun(mod));
  ReadStates(g_host.mods);
  for (size_t i = 0; i < ran.size(); ++i) {
    if (MayRun(g_host.mods[i]) == ran[i]) continue;
    Unload(g_host.mods[i]);
    Load(g_host.mods[i]);
  }
}

bool HasTick(const Mod& mod) {
  lua_rawgeti(g_host.lua, LUA_REGISTRYINDEX, mod.env_ref);
  const bool ticks = lua_getfield(g_host.lua, -1, "tick") == LUA_TFUNCTION;
  lua_pop(g_host.lua, 2);
  return ticks;
}

void Step(Mod& mod, double now) {
  mod.frame_ms = 0.0;
  if (mod.dead || now < mod.wake) return;
  if (!mod.waiting) {
    if (!mod.ticks) return;
    lua_rawgeti(mod.thread, LUA_REGISTRYINDEX, mod.env_ref);
    lua_getfield(mod.thread, -1, "tick");
    lua_remove(mod.thread, -2);
  }
  g_host.current = &mod;
  int results = 0;
  const double from = NowMs();
  const int status = Limited([&] { return lua_resume(mod.thread, g_host.lua, 0, &results); });
  mod.frame_ms = NowMs() - from;
  SeeInput(mod);
  g_host.current = nullptr;
  mod.waiting = status == LUA_YIELD;
  if (mod.waiting) {
    mod.wake = now + lua_tonumber(mod.thread, -1);
    lua_pop(mod.thread, results);
  } else if (status != LUA_OK) {
    Fail(mod);
  } else {
    lua_pop(mod.thread, results);
    if (!std::exchange(mod.started, true)) mod.ticks = HasTick(mod);
  }
}

void OpenCrashGuard() {
  g_guard_path = (Folder() / ".crash_guard").string();
#if REX_PLATFORM_SWITCH
  const std::string left = ReadText(g_guard_path);
#else
  const int file = open(g_guard_path.c_str(), O_RDWR | O_CREAT, 0644);
  if (file < 0 || ftruncate(file, sizeof(CrashGuard)) != 0) {
    REXLOG_WARN("[mods] {} not opened: a mod that crashes the game is not turned off", g_guard_path);
    if (file >= 0) close(file);
    return;
  }
  void* const mapped = mmap(nullptr, sizeof(CrashGuard), PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
  close(file);
  if (mapped != MAP_FAILED) g_guard = static_cast<CrashGuard*>(mapped);
  const std::string left(g_guard->text, strnlen(g_guard->text, sizeof(g_guard->text)));
  g_guard->text[0] = 0;
#endif
  const size_t tab = left.find('\t');
  if (tab == std::string::npos) return;
#if REX_PLATFORM_SWITCH
  std::error_code error;
  fs::remove(g_guard_path, error);
#endif
  ReadLists();
  const std::string id = left.substr(0, tab), command = left.substr(tab + 1);
  {
    std::lock_guard lock(g_files_mutex);
    g_crashed.emplace_back(id, command);
    WriteCrashed();
  }
  for (Mod& mod : FindMods()) {
    if (mod.id != id) continue;
    ReadModIni(mod);
    Notice(mod, ModText::kNoticeCrash);
  }
  REXLOG_ERROR("[mod {}] turned off: the game crashed inside {} last time", id, command);
}

void FilterGameInput(uint32_t user, void* state) {
  using namespace rex::input;
  if (g_next_input) g_next_input(user, state);
  if (user) return;
  static uint32_t hidden = 0;
  auto& pad = static_cast<X_INPUT_STATE*>(state)->gamepad;
  const uint32_t buttons = uint16_t(pad.buttons);
  hidden |= g_hide.exchange(0);
  if (buttons & X_INPUT_GAMEPAD_LEFT_SHOULDER) hidden |= g_shortcuts_left;
  if (buttons & X_INPUT_GAMEPAD_RIGHT_SHOULDER) hidden |= g_shortcuts_right;
  hidden &= buttons;
  pad.buttons = uint16_t(buttons & ~hidden);
}

uint32_t DirectionBit(const std::string& shortcut) {
  using namespace rex::input;
  if (shortcut.ends_with("Up")) return X_INPUT_GAMEPAD_DPAD_UP;
  if (shortcut.ends_with("Down")) return X_INPUT_GAMEPAD_DPAD_DOWN;
  if (shortcut.ends_with("Left")) return X_INPUT_GAMEPAD_DPAD_LEFT;
  if (shortcut.ends_with("Right")) return X_INPUT_GAMEPAD_DPAD_RIGHT;
  return 0;
}

void TakeShortcuts(const std::vector<ModInfo>& mods) {
  uint32_t left = 0, right = 0;
  for (const ModInfo& mod : mods)
    if (mod.has_menu) (mod.shortcut.starts_with('L') ? left : right) |= DirectionBit(mod.shortcut);
  g_shortcuts_left = left;
  g_shortcuts_right = right;
}

bool Start() {
  g_host.lua = lua_newstate(Allocate, nullptr);
  if (!g_host.lua) return false;
  lua_State* const lua = g_host.lua;
  lua_atpanic(lua, Panic);
  constexpr luaL_Reg kLibraries[] = {{LUA_GNAME, luaopen_base},       {LUA_COLIBNAME, luaopen_coroutine},
                                     {LUA_TABLIBNAME, luaopen_table}, {LUA_STRLIBNAME, luaopen_string},
                                     {LUA_MATHLIBNAME, luaopen_math}, {LUA_UTF8LIBNAME, luaopen_utf8}};
  for (const luaL_Reg& library : kLibraries) {
    luaL_requiref(lua, library.name, library.func, 1);
    lua_pop(lua, 1);
  }
  RegisterApi(lua);
  MakeProxies(lua);
  lua_sethook(lua, Watch, LUA_MASKCOUNT, kWatchEvery);
  LoadAll();
  g_next_input = std::exchange(rex::kernel::xam::g_after_input_state, &FilterGameInput);
  return true;
}

uint32_t ThreadId(PPCContext& ctx, uint8_t* base) { return script::Call(ctx, base, __imp__sub_82CEBF10, {}); }

std::string ScriptName(PPCContext& ctx, uint8_t* base) {
  const char* name = reinterpret_cast<const char*>(guest::Host(base, script::Call(ctx, base, __imp__sub_82CEBF48, {})));
  std::string text(name, strnlen(name, kLongestLine));
  std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return text;
}

bool InHostScript(PPCContext& ctx, uint8_t* base, uint32_t frame) {
  const uint32_t thread = ThreadId(ctx, base);
  if (thread == g_pick.thread) {
    g_pick.seen_at = frame;
    return true;
  }
  if (g_pick.thread && frame - g_pick.seen_at <= kScriptQuietFrames) return false;
  auto it = g_pick.allowed.find(thread);
  const bool known = it != g_pick.allowed.end();
  if (known && !it->second) return false;
  const std::string name = ScriptName(ctx, base);
  if (!known) {
    if (g_pick.allowed.size() >= kMostThreads) g_pick.allowed.clear();
    const std::vector<std::string> hosts = Split(REXCVAR_GET(gtav_mods_hosts));
    it = g_pick.allowed.emplace(thread, std::find(hosts.begin(), hosts.end(), name) != hosts.end()).first;
  }
  if (!it->second) return false;
  g_pick.thread = thread;
  g_pick.seen_at = frame;
  g_host.script = name;
  REXLOG_INFO("[mods] run inside {}", name);
  return true;
}

Mod* FindMod(const std::string& id) {
  const auto it = std::find_if(g_host.mods.begin(), g_host.mods.end(), [&](const Mod& mod) { return mod.id == id; });
  return it == g_host.mods.end() ? nullptr : &*it;
}

bool CallMenu(const char* function, Mod& mod) {
  lua_State* const lua = g_host.lua;
  const int top = lua_gettop(lua);
  bool answer = false;
  luaL_getsubtable(lua, LUA_REGISTRYINDEX, kLoadedLibraries);
  if (lua_getfield(lua, -1, "menu") == LUA_TTABLE && lua_getfield(lua, -1, function) == LUA_TFUNCTION) {
    lua_pushstring(lua, mod.id.c_str());
    Mod* const outer = std::exchange(g_host.current, &mod);
    if (Limited([&] { return lua_pcall(lua, 1, 1, 0); }) == LUA_OK) answer = lua_toboolean(lua, -1);
    else REXLOG_WARN("[mod {}] menu: {}", mod.id, FirstLine(lua_tostring(lua, -1)));
    g_host.current = outer;
  }
  lua_settop(lua, top);
  return answer;
}

void TurnOn(const std::string& id) {
  std::lock_guard lock(g_files_mutex);
  std::erase(g_off, id);
  std::erase_if(g_crashed, [&](const auto& crash) { return crash.first == id; });
  WriteOff();
  WriteCrashed();
}

void TurnOff(const std::string& id) {
  std::lock_guard lock(g_files_mutex);
  g_off.push_back(id);
  WriteOff();
}

std::string ShortcutKey(const std::string& id) { return "menu.pad." + id; }

void SetShortcut(const std::string& id, const std::string& buttons) {
  for (const Mod& mod : g_host.mods)
    if (buttons != kNoShortcut && StoredText(kSharedStore, ShortcutKey(mod.id)) == buttons)
      StoreText(kSharedStore, ShortcutKey(mod.id), kNoShortcut);
  StoreText(kSharedStore, ShortcutKey(id), buttons);
}

void Answer(const Asked& asked) {
  REXLOG_INFO("[mods] asked: {} {} {}", int(asked.request), asked.id, asked.value);
  Mod* const mod = FindMod(asked.id);
  if (asked.request == Request::kReload) {
    LoadAll();
  } else if (!mod) {
    return;
  } else if (asked.request == Request::kTurnOn || asked.request == Request::kTurnOff) {
    LoadChanged();
  } else if (asked.request == Request::kRestart) {
    Unload(*mod);
    Load(*mod);
  } else if (asked.request == Request::kOpenMenu) {
    if (!mod->dead) CallMenu("OpenFor", *mod);
  } else if (asked.request == Request::kShortcut) {
    SetShortcut(asked.id, asked.value);
  }
}

ModInfo InfoOf(const Mod& mod) {
  ModInfo info{mod.id, mod.title, mod.description, mod.blocked.empty() ? mod.error : mod.blocked,
               StoredText(kSharedStore, ShortcutKey(mod.id)), StatusOf(mod)};
  info.newer = mod.api > kApiVersion;
  return info;
}

void Publish() {
  std::vector<ModInfo> list;
  for (Mod& mod : g_host.mods) {
    ModInfo info = InfoOf(mod);
    info.has_menu = !mod.dead && CallMenu("Has", mod);
    list.push_back(std::move(info));
  }
  TakeShortcuts(list);
  std::lock_guard lock(g_list_mutex);
  g_list = std::move(list);
}

void PublishBeforeStart() {
  std::vector<Mod> mods = ReadMods();
  std::lock_guard lock(g_list_mutex);
  for (Mod& mod : mods) {
    mod.dead = !MayRun(mod);
    g_list.push_back(InfoOf(mod));
  }
}

void AnswerAll() {
  std::vector<Asked> asked;
  {
    std::lock_guard lock(g_asked_mutex);
    asked = g_asked;
  }
  if (asked.empty()) return;
  for (const Asked& one : asked) Answer(one);
  Publish();
  std::lock_guard lock(g_asked_mutex);
  g_asked.erase(g_asked.begin(), g_asked.begin() + ptrdiff_t(asked.size()));
}

Delay DelayOf(const Asked& asked) {
  if (Paused()) return Delay::kPause;
  return NowMs() - asked.at > kAnsweredByMs ? Delay::kLoading : Delay::kNone;
}

void Foresee(ModInfo& mod, const Asked& asked) {
  mod.delay = DelayOf(asked);
  if (asked.request == Request::kShortcut) mod.shortcut = asked.value;
  if (asked.request == Request::kTurnOn) mod.status = Status::kRunning;
  if (asked.request != Request::kTurnOff) return;
  mod.status = Status::kOff;
  mod.has_menu = false;
}

void Rest() {
  g_resting = true;
  for (Mod& mod : g_host.mods) Unload(mod);
  TakeShortcuts({});
  SaveStores();
  REXLOG_INFO("[mods] off in GTA Online");
}

void RunFrame() {
  const double now = NowMs();
  AnswerAll();
  ReadPad();
  if (!g_notices.empty()) {
    PostNotice(g_notices.front());
    g_notices.erase(g_notices.begin());
  }
  CallLibraries("__frame", nullptr);
  for (Mod& mod : g_host.mods) {
    Step(mod, now);
    mod.average_ms += (mod.frame_ms - mod.average_ms) / 20.0;
  }
  if (now - g_saved_at < kSaveEveryMs) return;
  g_saved_at = now;
  SaveStores();
  Publish();
}

}  // namespace

double NowMs() {
  static const auto started = std::chrono::steady_clock::now();
  return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
}

const char* LanguageCode() {
  constexpr const char* kCodes[] = {"en", "fr", "de", "it", "es", "pl", "ru", "pt", "ja", "ko", "zh", "zh"};
  return kCodes[blur::GameMenuLanguageRow()];
}

fs::path Folder() {
  const fs::path folder = REXCVAR_GET(gtav_mods_folder);
  return folder.is_absolute() ? folder : rex::filesystem::GetExecutableFolder() / folder;
}

std::string FirstLine(const char* text, size_t longest) {
  const std::string all = text ? text : "an error that is not a string";
  return all.substr(0, std::min(all.find('\n'), longest));
}

Status StatusOf(const Mod& mod) {
  if (!mod.enabled) return Status::kOff;
  if (mod.crashed) return Status::kCrashed;
  if (!mod.blocked.empty()) return Status::kBlocked;
  if (mod.dead) return Status::kStopped;
  return mod.started && !mod.ticks && !mod.waiting ? Status::kFinished : Status::kRunning;
}

void HideFromGame(uint32_t buttons) { g_hide |= buttons; }

void BeginCommand(const char* command) {
  g_flight_mod = g_host.current ? g_host.current->id.c_str() : "";
  g_flight_command = command;
#if !REX_PLATFORM_SWITCH
  std::snprintf(g_guard->text, sizeof(g_guard->text), "%s\t%s", g_flight_mod, command);
#endif
}

void EndCommand() {
  g_flight_command = nullptr;
  g_guard->text[0] = 0;
}

void Configure() {
  if (!REXCVAR_GET(gtav_mods)) return;
  if (FindMods().empty()) return;
  OpenCrashGuard();
  PublishBeforeStart();
  g_present = true;
  REXLOG_INFO("[mods] on, folder {}", Folder().string());
}

bool Due(const uint8_t* base) {
  return g_present.load(std::memory_order_relaxed) && !(g_resting && online::Now()) && Get(base + kGameFrames) != g_ran_at;
}

void Run(PPCContext& ctx, uint8_t* base) {
  const uint32_t frame = Get(base + kGameFrames);
  if (!InHostScript(ctx, base, frame)) return;
  g_ran_at = frame;
  const PPCContext saved = ctx;
  g_host.ctx = &ctx;
  g_host.base = base;
  g_host.frame = frame;
  g_host.hero = script::Call(ctx, base, __imp__sub_82CE9CA8, {});
  g_host.changed_game = false;
  if (online::Now()) {
    Rest();
  } else if (g_host.lua || Start()) {
    if (g_resting) LoadAll();
    g_started = true;
    RunFrame();
  } else {
    g_present = false;
  }
  g_host.ctx = nullptr;
  ctx = saved;
  if (g_host.changed_game) cheats::MarkCheat(ctx, base);
}

std::vector<ModInfo> List() {
  std::scoped_lock lock(g_asked_mutex, g_list_mutex);
  std::vector<ModInfo> list = g_list;
  for (const Asked& asked : g_asked)
    for (ModInfo& mod : list)
      if (mod.id == asked.id) Foresee(mod, asked);
  return list;
}

std::string Titles() {
  std::string titles;
  for (Mod& mod : FindMods()) {
    ReadModIni(mod);
    titles += mod.title + mod.description;
  }
  return titles;
}

Delay ReloadDelay() {
  std::lock_guard lock(g_asked_mutex);
  const auto asked = std::find_if(g_asked.begin(), g_asked.end(), [](const Asked& one) { return one.request == Request::kReload; });
  return asked == g_asked.end() ? Delay::kNone : DelayOf(*asked);
}

bool Paused() {
  return g_started && menu::PauseMenuOpen(rex::system::kernel_memory()->virtual_membase());
}

void Ask(Request request, std::string id, std::string value) {
  if (request == Request::kTurnOn) TurnOn(id);
  if (request == Request::kTurnOff) TurnOff(id);
  std::lock_guard lock(g_asked_mutex);
  std::erase_if(g_asked, [&](const Asked& one) { return one.request == request && one.id == id && one.value == value; });
  g_asked.push_back({request, std::move(id), std::move(value), NowMs()});
}

}  // namespace gtav::mods

#if REX_PLATFORM_SWITCH
extern "C" bool RexAppCrashNote(const char** path, const char** mod, const char** command) {
  using namespace gtav::mods;
  if (!g_flight_command) return false;
  *path = g_guard_path.c_str();
  *mod = g_flight_mod;
  *command = g_flight_command;
  return true;
}
#endif
