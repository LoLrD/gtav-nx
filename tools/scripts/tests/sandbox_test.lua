-- sandbox_test.lua: the host's sandbox. Run with the three mods in tests/sandbox/ (copied next to
-- it, tools/scripts/run_tests.sh does) and --gtav_scripts_memory_mb=64. Logs PASS/FAIL lines and
-- "sandbox test done: N failure(s)".
--   sandbox_bomb.lua   allocates until it hits the memory limit      -> stopped, "not enough memory"
--   sandbox_spin.lua   loops without wait()                          -> stopped by the watchdog
--   sandbox_tamper.lua overwrites shared functions and libraries      -> only its own copies change
local failures = 0
local function check(name, ok, detail)
  if not ok then failures = failures + 1 end
  log((ok and "PASS " or "FAIL ") .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
end
local function mod(id)
  for _, m in ipairs(game.mods()) do if m.id == id then return m end end
end

while Nb.GET_IS_LOADING_SCREEN_ACTIVE() or not Nb.IS_SCREEN_FADED_IN() do wait(500) end

-- Precompiled chunks are refused (they can break out of the sandbox); text loads into our globals.
local bin_ok, bin_err = load(string.dump(function() return 1 end))
check("load() refuses precompiled chunks", bin_ok == nil and tostring(bin_err):find("binary") ~= nil, bin_err)
local f = load("sandbox_value = 42")
f()
check("load()ed code writes this script's globals", sandbox_value == 42 and rawget(_G, "sandbox_value") == 42)
check("_G is this script's own table", _G ~= nil and _G.sandbox_value == 42)
check("no io, os, package, debug or loadfile", io == nil and os == nil and package == nil and debug == nil and loadfile == nil)
check("string metatable is locked", getmetatable("") ~= nil and type(getmetatable("")) ~= "table", type(getmetatable("")))
check("game.api() is 2 or later", game.api() >= 2, game.api())

-- Wait for the other three to do their worst.
local t0 = game.time()
while game.time() - t0 < 20000 do
  local b, s, t = mod("sandbox_bomb.lua"), mod("sandbox_spin.lua"), mod("sandbox_tamper.lua")
  if b and s and t and b.status == "stopped" and s.status == "stopped" and shared.tamper_done then break end
  wait(100)
end
local b, s = mod("sandbox_bomb.lua"), mod("sandbox_spin.lua")
check("a memory bomb is stopped", b and b.status == "stopped" and b.error:find("not enough memory") ~= nil,
  b and (b.status .. " / " .. b.error) or "not running")
check("an endless loop is stopped", s and s.status == "stopped" and s.error:find("without wait") ~= nil,
  s and (s.status .. " / " .. s.error) or "not running")
check("the tamper mod ran", shared.tamper_done == true, shared.tamper_done)
check("string.upper still works here", string.upper("ok") == "OK")
check("string.rep still works here", ("ab"):rep(2) == "abab")
check("N still calls commands here", type(N.PLAYER_PED_ID()) == "number")
check("PLAYER namespace still works here", type(PLAYER.PLAYER_PED_ID()) == "number")
check("wait() still works here", pcall(wait, 0))
check("math.floor still works here", math.floor(2.5) == 2)
check("the tamper mod's own copy changed", shared.tamper_saw_own_change == true, shared.tamper_saw_own_change)

-- Presses are measured from what this script saw when it last ran: a key that went down while it
-- was in wait() still counts as pressed when it wakes, once.
key.inject("F9", true)
wait(300)
check("a press made while waiting is seen on waking", key.pressed("F9"))
check("... once", (function() wait(0) return not key.pressed("F9") end)())
key.inject("F9", false)
wait(300)
check("a release made while waiting is seen on waking", key.released("F9"))
log("sandbox test done: " .. failures .. " failure(s)")
