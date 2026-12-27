-- pursuit_test.lua: Pursuit's features, each driven directly and checked. Run alone (with
-- pursuit.lua and lib/pursuit_shared.lua) and --gtav_scripts_test=true. Logs PASS/FAIL lines and
-- "pursuit test done: N failure(s)".
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)
local Menu = require("menu")
local P = require("pursuit_shared")
local failures = 0
local function check(name, ok, detail)
  if not ok then failures = failures + 1 end
  log((ok and "PASS " or "FAIL ") .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
end
local function press(k) key.inject(k, true) wait(0) wait(0) key.inject(k, false) wait(150) end
local function me() return N.PLAYER_PED_ID() end
local function wanted() return N.GET_PLAYER_WANTED_LEVEL(N.PLAYER_ID()) end
local function close()
  for _ = 1, 20 do if Menu.Active() ~= "pursuit" then return end press(P.config.menu_key) wait(200) end
end
local function menu_action(label)
  close()
  press(P.config.menu_key)
  local m = P.menu
  for i, it in ipairs(m.items) do
    if it.label == label then
      local guard = 0
      while m.index ~= i and guard < 40 do press(m.index < i and "Down" or "Up") guard = guard + 1 end
    end
  end
  press("Return")
  close()
end
local function load(name)
  local h = joaat(name)
  N.REQUEST_MODEL(h)
  local t0 = game.time()
  while not Nb.HAS_MODEL_LOADED(h) and game.time() - t0 < 5000 do wait(0) end
  return h
end
local function spawn_cop(dist)
  local h = load("S_M_Y_COP_01")
  local x, y, z = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me(), 0.0, dist, 0.0)
  local ped = N.CREATE_PED(6, h, x, y, z, 0.0, true, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  return ped
end
local function delete(e)
  if e and e ~= 0 and Nb.DOES_ENTITY_EXIST(e) then
    N.SET_ENTITY_AS_MISSION_ENTITY(e, true, true)
    N.DELETE_ENTITY(native.ref(e))
  end
end

while Nb.GET_IS_LOADING_SCREEN_ACTIVE() or not Nb.IS_SCREEN_FADED_IN() do wait(500) end
wait(65000)  -- past the input script's A presses for the autosave prompt (A also selects in menus)
check("pursuit.lua is running", P.menu ~= nil)
if not P.menu then log("pursuit test done: 1 failure(s)") return end
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), true)

local used = {"GET_PLAYER_WANTED_LEVEL", "SET_PLAYER_WANTED_LEVEL", "SET_PLAYER_WANTED_LEVEL_NOW",
  "CLEAR_PLAYER_WANTED_LEVEL", "GET_PED_TYPE", "IS_PED_A_PLAYER", "SET_PED_ARMOUR", "SET_PED_ACCURACY",
  "SET_PED_COMBAT_ABILITY", "GIVE_WEAPON_TO_PED", "GET_CLOSEST_VEHICLE_NODE_WITH_HEADING", "CREATE_OBJECT",
  "PLACE_OBJECT_ON_GROUND_PROPERLY", "CREATE_VEHICLE", "SET_VEHICLE_SIREN", "CREATE_PED", "TASK_COMBAT_PED",
  "SET_VEHICLE_TYRE_BURST", "TASK_HANDS_UP", "CLEAR_PED_TASKS", "STAT_GET_INT", "STAT_SET_INT",
  "SET_ENTITY_AS_MISSION_ENTITY", "DELETE_ENTITY", "SET_ENTITY_AS_NO_LONGER_NEEDED", "SET_PED_AS_NO_LONGER_NEEDED",
  "BEGIN_TEXT_COMMAND_DISPLAY_HELP", "END_TEXT_COMMAND_DISPLAY_HELP", "SET_TEXT_OUTLINE", "SET_TEXT_CENTRE",
  "ARE_NODES_LOADED_FOR_AREA", "LOAD_ALL_PATH_NODES"}
local missing = {}
for _, n in ipairs(used) do if not native.exists(n) then missing[#missing + 1] = n end end
check("every command Pursuit uses exists", #missing == 0, table.concat(missing, " "))

-- 1. Wanted level from the menu, and the chase starting.
N.CLEAR_PLAYER_WANTED_LEVEL(N.PLAYER_ID())
wait(500)
menu_action("Wanted level +1") menu_action("Wanted level +1")
wait(500)
check("menu: Wanted level +1 twice gives 2 stars", wanted() == 2, wanted())
wait(500)
check("a chase starts with the wanted level", P.chase.active == true)

-- 2. Tougher police: a cop near the player gets upgraded for 2 stars.
local cop = spawn_cop(12.0)
local t0 = game.time()
while game.time() - t0 < 5000 and N.GET_PED_ARMOUR(cop) == 0 do wait(100) end
check("tougher police: armour for 2 stars", N.GET_PED_ARMOUR(cop) == 40, N.GET_PED_ARMOUR(cop))
check("tougher police: a pistol", Nb.HAS_PED_GOT_WEAPON(cop, joaat("WEAPON_PISTOL"), false))
delete(cop)

-- 3. Onto the nearest road, facing along it, in a car (after the area's road nodes are loaded).
local px, py, pz = Nv.GET_ENTITY_COORDS(me(), true)
log("road nodes loaded around the player: " .. tostring(Nb.ARE_NODES_LOADED_FOR_AREA(px - 150.0, py - 150.0, px + 150.0, py + 150.0)))
N.LOAD_ALL_PATH_NODES(true)
local tn = game.time()
while not Nb.ARE_NODES_LOADED_FOR_AREA(px - 150.0, py - 150.0, px + 150.0, py + 150.0) and game.time() - tn < 10000 do wait(100) end
log("after LOAD_ALL_PATH_NODES: " .. tostring(Nb.ARE_NODES_LOADED_FOR_AREA(px - 150.0, py - 150.0, px + 150.0, py + 150.0)))
local node, node_h = native.ref(), native.ref()
local on_road = Nb.GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(px, py, pz, node, node_h, 1, 3.0, 0)
local rx0, ry0, rz0 = node:vec()
check("a road node near the player", on_road and (rx0 - px) ^ 2 + (ry0 - py) ^ 2 < 150.0 ^ 2,
  string.format("%.0f m away", math.sqrt((rx0 - px) ^ 2 + (ry0 - py) ^ 2)))
local car_h = load("BUFFALO")
local car = N.CREATE_VEHICLE(car_h, rx0, ry0, rz0 + 0.5, node_h:float(), true, false)
N.SET_MODEL_AS_NO_LONGER_NEEDED(car_h)
N.SET_VEHICLE_ON_GROUND_PROPERLY(car)
N.SET_PED_INTO_VEHICLE(me(), car, -1)
wait(1500)
check("the player is in the test car", Nb.IS_PED_IN_VEHICLE(me(), car, false))

-- 4. Spike strips burst the tyres of a car driving over them.
local sx, sy, sz = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car, 0.0, 15.0, 0.0)
local strip = P.lay_spikes(sx, sy, sz, Nf.GET_ENTITY_HEADING(car))
check("a spike strip is laid (model in the game)", strip ~= nil and Nb.DOES_ENTITY_EXIST(strip))
local t1 = game.time()
while game.time() - t1 < 3000 and not (P.tyres_burst or Nb.IS_VEHICLE_TYRE_BURST(car, 0, false)) do
  N.SET_VEHICLE_FORWARD_SPEED(car, 10.0)
  wait(0)
end
N.SET_VEHICLE_FORWARD_SPEED(car, 0.0)
wait(500)
local cx2, cy2 = Nv.GET_ENTITY_COORDS(car, true)
check("driving over it bursts the tyres", Nb.IS_VEHICLE_TYRE_BURST(car, 0, false) or Nb.IS_VEHICLE_TYRE_BURST(car, 1, false),
  string.format("bursts %s, car %.1f m from the strip", tostring(P.tyres_burst), math.sqrt((cx2 - sx) ^ 2 + (cy2 - sy) ^ 2)))

-- 5. A roadblock on the road ahead.
local rx, ry, rz, rh = P.road_ahead(60.0)
if not rx then wait(2000) rx, ry, rz, rh = P.road_ahead(60.0) end
check("a road point 60 m ahead", rx ~= nil)
if rx then
  local v = P.build_roadblock(rx, ry, rz, rh)
  local b = P.blocks[#P.blocks]
  check("a roadblock: police car", v ~= nil and Nb.DOES_ENTITY_EXIST(v))
  check("a roadblock: two officers with their guns", b and #b.peds == 2 and
    Nb.HAS_PED_GOT_WEAPON(b.peds[1], joaat("WEAPON_PUMPSHOTGUN"), false) and
    Nb.HAS_PED_GOT_WEAPON(b.peds[2], joaat("WEAPON_CARBINERIFLE"), false), b and #b.peds)
end

-- 6. The chase ends and is summed up. (The roadblock's officers would keep the wanted level up:
-- stand them down and drive away first.)
for _, b in ipairs(P.blocks) do for _, ped in ipairs(b.peds) do N.CLEAR_PED_TASKS(ped) N.TASK_STAND_STILL(ped, 30000) end end
local fx, fy, fz = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(car, 0.0, -250.0, 0.0)
N.SET_ENTITY_COORDS(car, fx, fy, fz + 2.0, false, false, false, false)
N.SET_VEHICLE_ON_GROUND_PROPERLY(car)
local tc = game.time()
while N.GET_PLAYER_WANTED_LEVEL(N.PLAYER_ID()) > 0 and game.time() - tc < 8000 do
  N.CLEAR_PLAYER_WANTED_LEVEL(N.PLAYER_ID())
  wait(500)
end
wait(1000)
check("the chase ends with the wanted level", P.chase.active == false)
check("the summary has the chase's peak (2 stars)", P.last_chase and P.last_chase.peak == 2, P.last_chase and P.last_chase.peak)
check("the roadblock is released when the chase ends", #P.blocks == 0, #P.blocks)

-- 7. Surrender: on foot, standing, 1 star, a cop close by, hold L. (Back at the road point from
-- step 3: known ground.)
N.TASK_LEAVE_VEHICLE(me(), car, 16)
t0 = game.time()
while Nb.IS_PED_IN_ANY_VEHICLE(me(), false) and game.time() - t0 < 5000 do wait(100) end
N.SET_ENTITY_COORDS(me(), rx0 + 4.0, ry0, rz0 + 1.0, false, false, false, false)
t0 = game.time()
while Nf.GET_ENTITY_SPEED(me()) > 0.3 and game.time() - t0 < 6000 do wait(100) end
wait(1000)
N.SET_PLAYER_WANTED_LEVEL(N.PLAYER_ID(), 1, false) N.SET_PLAYER_WANTED_LEVEL_NOW(N.PLAYER_ID(), false)
wait(500)
local cop2 = spawn_cop(4.0)
N.TASK_STAND_STILL(cop2, 20000)
wait(500)
key.inject(P.config.surrender_key, true)
t0 = game.time()
while not P.surrender.active and (P.surrendered or 0) == 0 and game.time() - t0 < 4000 do wait(100) end
key.inject(P.config.surrender_key, false)
check("holding L puts the hands up", P.surrender.active or (P.surrendered or 0) > 0, P.surrender_state)
t0 = game.time()
while wanted() > 0 and game.time() - t0 < 8000 do wait(100) end
check("giving up clears the wanted level", wanted() == 0, wanted())
check("and counts a surrender", (P.surrendered or 0) == 1, P.surrendered)

delete(cop2) delete(car)
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), false)
log("pursuit test done: " .. failures .. " failure(s)")
