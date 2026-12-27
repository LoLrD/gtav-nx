-- Unattended test for the Chaos Mod port (run with --gtav_scripts_test=true).
-- After 5 s it runs every effect of lib/chaos_effects.lua one by one for a few seconds and logs
--   PASS <id>             started, ticked and stopped without an error
--   FAIL <id>: <error>    an error in start/tick/stop (the error says which)
--   SKIP <id>: <reason>   a command or model this version of the game doesn't have
-- The player is kept invincible except for the effects that are meant to kill (run last).
-- The chaos mod (main.lua) pauses its own timer while this runs (they share the library's test_active flag).
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)

local E = require("chaos_effects")

local RUN_MS = 3000      -- how long each timed effect runs
local ONESHOT_MS = 1500  -- settle time after a one-shot effect

local function me() return N.PLAYER_PED_ID() end
local function pl() return N.PLAYER_ID() end
local function result(status, id, detail)
  log(string.format("%s %s%s", status, id, detail and (": " .. tostring(detail)) or ""))
end

-- Puts the world back between effects so one effect doesn't break the next.
local function reset_world(protect)
  N.SET_TIME_SCALE(1.0)
  N.SET_GRAVITY_LEVEL(0)
  N.CLEAR_TIMECYCLE_MODIFIER()
  N.STOP_GAMEPLAY_CAM_SHAKING(true)
  N.CLEAR_PLAYER_WANTED_LEVEL(pl())
  N.SET_PLAYER_INVINCIBLE(pl(), protect)
end

-- Waits (up to 30 s) until the player is alive and in control again after a deadly effect.
local function wait_for_player()
  local t0 = game.time()
  while game.time() - t0 < 30000 do
    local p = me()
    if Nb.DOES_ENTITY_EXIST(p) and not Nb.IS_ENTITY_DEAD(p) and Nb.IS_PLAYER_CONTROL_ON(pl()) then return true end
    wait(250)
  end
  return false
end

-- START_AT: skip the effects before this id (to re-test from a crash); nil runs them all.
local START_AT = nil
local started = START_AT == nil

local function run(eff, protect)
  log("RUN " .. eff.id)  -- (the last RUN before a crash names the culprit)
  reset_world(protect)
  local status, msg = E.start(eff.id)
  if status ~= "ok" then
    result(status == "skip" and "SKIP" or "FAIL", eff.id, msg)
    return status
  end
  local t_end = game.time() + (E.duration_of(eff) > 0 and RUN_MS or ONESHOT_MS)
  while game.time() < t_end and E.is_active(eff) and eff.last_status == "ok" do
    if protect then N.SET_PLAYER_INVINCIBLE(pl(), true) end
    E.update()
    wait(0)
  end
  status, msg = E.stop(eff)
  if status == "ok" then
    result("PASS", eff.id)
  else
    result(status == "skip" and "SKIP" or "FAIL", eff.id, msg)
  end
  return status
end

wait(5000)
log(string.format("chaos test: %d effects", #E.effects))
E.test_active = true
E.stop_all()
wait_for_player()

local counts = {ok = 0, fail = 0, skip = 0}
local deadly = {}
for _, eff in ipairs(E.effects) do
  if eff.id == START_AT then started = true end
  if not started then
    -- skipped (START_AT)
  elseif eff.kills then
    deadly[#deadly + 1] = eff
  else
    local st = run(eff, true)
    counts[st] = (counts[st] or 0) + 1
    wait(300)
  end
end
reset_world(false)
for _, eff in ipairs(deadly) do
  local st = run(eff, false)
  counts[st] = (counts[st] or 0) + 1
  wait(1500)
  if not wait_for_player() then log("chaos test: player did not come back after " .. eff.id) end
end
reset_world(false)
E.stop_all()
E.test_active = false

-- The chaos mod (main.lua) itself: shared.chaos_run and the I key.
if type(shared.chaos_run) == "function" then
  local before = E.started_count or 0
  local st = shared.chaos_run("time_morning")
  result((st == "ok" and (E.started_count or 0) > before) and "PASS" or "FAIL", "chaos_run global", st)
  wait(500)
  before = E.started_count or 0
  key.inject("I", true) wait(0) wait(0) key.inject("I", false)
  wait(1500)
  local now_count = E.started_count or 0
  result(now_count > before and "PASS" or "FAIL", "I starts the next effect", E.last_started)
  E.stop_all()
else
  result("SKIP", "chaos_run global", "the chaos mod is not running")
end

log(string.format("chaos test done: %d passed, %d failed, %d skipped", counts.ok, counts.fail, counts.skip))
