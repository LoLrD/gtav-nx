-- speedo_test.lua: drives the Speedometer menu with injected keys and checks the results.
-- Needs --gtav_scripts_test=true, speedo.lua in scripts/ and lib/speedo_shared.lua in scripts/lib/.
-- Run it on its own (not together with zombies_test.lua / fuel_test.lua). Logs PASS/FAIL lines.
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)

local SP = require("speedo_shared")
local Menu = require("menu")

local fails = 0
local function check(name, ok, detail)
  if not ok then fails = fails + 1 end
  log((ok and "PASS " or "FAIL ") .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
  return ok
end
local function press(k, times)
  for _ = 1, times or 1 do
    key.inject(k, true) wait(0) wait(0)
    key.inject(k, false) wait(120)
  end
end
local function goto_item(m, n)
  local guard = 0
  while m.index ~= n and guard < 40 do
    press(m.index < n and "Down" or "Up")
    guard = guard + 1
  end
  return m.index == n
end
local function wait_for(cond, ms)
  local t0 = game.time()
  while game.time() - t0 < ms do
    if cond() then return true end
    wait(50)
  end
  return cond()
end
local function me() return N.PLAYER_PED_ID() end
local function open_menu()
  if Menu.Active() ~= "speedo" then press(SP.settings.menu_key) end
  return Menu.Active() == "speedo"
end
local function close_menu()
  if Menu.Active() == "speedo" then press(SP.settings.menu_key) end
end
-- Main menu (speedo.lua): 1 Mod enabled, 2 Units, 3 Speed factor, 4 Toggle HUD, 5 Features,
-- 6 Visual, 7 Placement, 8 Touch button. Units: 1 Road ... Placement: 1 Size, 2 Position X, 3 Y.

wait(8000)
if not check("speedo.lua is running (lib/speedo_shared.lua shared state)", SP.menus ~= nil and SP.settings ~= nil) then
  log("speedo test aborted")
  return
end
SP.settings.units.road = "km/h"
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), true)

-- 1. HUD fades in in a car.
local model = joaat("blista")
N.REQUEST_MODEL(model)
local t0 = game.time()
while not Nb.HAS_MODEL_LOADED(model) and game.time() - t0 < 5000 do wait(0) end
local x, y, z = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me(), 0.0, 5.0, 0.0)
local car = N.CREATE_VEHICLE(model, x, y, z, Nf.GET_ENTITY_HEADING(me()), false, false)
N.SET_MODEL_AS_NO_LONGER_NEEDED(model)
if not check("test car created", car ~= 0, car) then return end
N.SET_VEHICLE_ON_GROUND_PROPERLY(car)
N.SET_PED_INTO_VEHICLE(me(), car, -1)
N.SET_VEHICLE_ENGINE_ON(car, true, true)
check("HUD visible in the car", wait_for(function() return SP.visible == true end, 2000))
check("HUD fully faded in", wait_for(function() return (SP.fade or 0) >= 0.99 end, 4000), SP.fade)

-- 2. Speed in km/h. The car is put back where it started before every reading (after the first
-- reading it kept rolling at 20 m/s during the menu steps and hit something), and the readout is
-- compared with GET_ENTITY_SPEED in the same frames, not only with the 20 m/s we asked for.
local sx, sy, sz = Nv.GET_ENTITY_COORDS(car, true)
local sh = Nf.GET_ENTITY_HEADING(car)
local FACTOR = {["km/h"] = 3.6, ["mph"] = 2.23693629}
local function park()
  N.SET_VEHICLE_FORWARD_SPEED(car, 0.0)
  N.SET_ENTITY_COORDS(car, sx, sy, sz, false, false, false, false)
  N.SET_ENTITY_HEADING(car, sh)
  N.SET_VEHICLE_ON_GROUND_PROPERLY(car)
  wait(300)
end
-- Returns the readout, its unit and the readout expected from the car's real speed.
local function speed_reading()
  park()
  local v, u, want = -1, nil, 0
  for _ = 1, 4 do
    N.SET_VEHICLE_FORWARD_SPEED(car, 20.0)
    wait(0)
    v, u = SP.value or -1, SP.unit
    want = Nf.GET_ENTITY_SPEED(car) * (FACTOR[u or "km/h"] or 3.6)
  end
  park()
  return v, u, want
end
local function close_to(v, want) return math.abs(v - want) <= math.max(3.0, want * 0.15) end
local v, u, want = speed_reading()
check("unit km/h", u == "km/h", u)
check("20 m/s shows about 72 km/h", v >= 40 and v <= 80, v)
check("km/h readout matches the car's speed", close_to(v, want), string.format("%d vs %.1f", v, want))

-- 3. Road unit to mph through the menu.
open_menu()
goto_item(SP.menus.main, 2)
press("Return")
goto_item(SP.menus.units, 1)
press("Left")                                  -- km/h -> mph
press("Backspace")
close_menu()
check("road unit set to mph from the menu", SP.settings.units.road == "mph", SP.settings.units.road)
v, u, want = speed_reading()
check("unit mph", u == "mph", u)
check("20 m/s shows about 45 mph", v >= 25 and v <= 50, v)
check("mph readout matches the car's speed", close_to(v, want), string.format("%d vs %.1f", v, want))

-- 4. Position X through the menu.
local x0 = SP.settings.x
open_menu()
goto_item(SP.menus.main, 7)
press("Return")
goto_item(SP.menus.placement, 2)
press("Right")
local x1 = SP.settings.x
press("Left")
press("Backspace")
close_menu()
check("position X moves with the menu", x1 > x0 and math.abs(SP.settings.x - x0) < 0.001, x0 .. " -> " .. x1)

-- 5. Mod off from the menu hides the HUD; on again shows it.
open_menu()
goto_item(SP.menus.main, 1)
press("Return")
close_menu()
wait(200)
check("mod off hides the HUD", SP.settings.enabled == false and SP.visible == false)
open_menu()
goto_item(SP.menus.main, 1)
press("Return")
close_menu()
check("mod on shows it again", wait_for(function() return SP.visible == true end, 2000))

-- 6. Out of the car the HUD fades out.
N.TASK_LEAVE_VEHICLE(me(), car, 16)
check("HUD hidden on foot", wait_for(function() return SP.visible == false end, 4000), SP.fade)

-- cleanup
SP.settings.units.road = "km/h"
N.SET_ENTITY_AS_MISSION_ENTITY(car, true, true)
N.DELETE_ENTITY(native.ref(car))
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), false)
log(string.format("speedo test done: %d failure(s)", fails))
