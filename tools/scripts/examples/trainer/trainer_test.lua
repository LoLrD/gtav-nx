-- trainer_test.lua: drives the Mods Trainer's menu with keys and checks what each action does.
-- Run alone (with trainer.lua and lib/trainer_shared.lua) and --gtav_scripts_test=true. Logs
-- PASS/FAIL lines and "trainer test done: N failure(s)". DLC checks are skipped without the DLC.
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)
local Menu = require("menu")
local T = require("trainer_shared")
local failures = 0
local function check(name, ok, detail)
  if not ok then failures = failures + 1 end
  log((ok and "PASS " or "FAIL ") .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
end
local function press(k) key.inject(k, true) wait(0) wait(0) key.inject(k, false) wait(150) end
local function me() return N.PLAYER_PED_ID() end

-- The menu on top of the trainer's stack is the one whose items we walk.
-- Some actions wait (teleport finds the ground), and the trainer misses keys meanwhile: close until
-- it is closed, and always open from the main menu.
local function close()
  for _ = 1, 20 do
    if Menu.Active() ~= "trainer" then return end
    press(T.config.menu_key)
    wait(200)
  end
end
local function open_main()
  close()
  press(T.config.menu_key)
  return Menu.Active() == "trainer"
end
local function goto_label(m, label)
  for i, it in ipairs(m.items) do
    if it.label == label then
      local guard = 0
      while m.index ~= i and guard < 80 do press(m.index < i and "Down" or "Up") guard = guard + 1 end
      return m.index == i
    end
  end
  return false
end
-- Opens the trainer and walks a path of labels, pressing Return on each.
local function choose(...)
  open_main()
  local path, m = {...}, T.menus.main
  for i, label in ipairs(path) do
    if not goto_label(m, label) then log("menu item not found: " .. label) close() return false end
    local it = m.items[m.index]
    press("Return")
    if it.kind == "submenu" then m = it.sub end
    if i == #path then break end
  end
  return true
end
-- Steps a list item (Left/Right) in a menu reached by a path.
local function step_list(path, label, times, k)
  open_main()
  local m = T.menus.main
  for _, l in ipairs(path) do goto_label(m, l) local it = m.items[m.index] press("Return") m = it.sub end
  goto_label(m, label)
  for _ = 1, times do press(k or "Right") end
end

while Nb.GET_IS_LOADING_SCREEN_ACTIVE() or not Nb.IS_SCREEN_FADED_IN() do wait(500) end
wait(65000)  -- past the input script's A presses for the autosave prompt (A also selects in menus)
check("trainer.lua is running", T.menus ~= nil)
if not T.menus then log("trainer test done: 1 failure(s)") return end

-- Every command the trainer uses exists in this game.
local used = {"SET_PLAYER_INVINCIBLE", "GET_ENTITY_MAX_HEALTH", "SET_ENTITY_HEALTH", "SET_PED_ARMOUR",
  "CLEAR_PLAYER_WANTED_LEVEL", "SET_MAX_WANTED_LEVEL", "SET_PLAYER_WANTED_LEVEL", "SET_PLAYER_WANTED_LEVEL_NOW",
  "SET_RUN_SPRINT_MULTIPLIER_FOR_PLAYER", "SET_SWIM_MULTIPLIER_FOR_PLAYER", "SET_SUPER_JUMP_THIS_FRAME",
  "SET_PLAYER_NOISE_MULTIPLIER", "SET_PED_INFINITE_AMMO_CLIP", "GIVE_WEAPON_TO_PED", "REMOVE_ALL_PED_WEAPONS",
  "IS_WEAPON_VALID", "GET_FIRST_BLIP_INFO_ID", "GET_BLIP_INFO_ID_COORD", "DOES_BLIP_EXIST",
  "GET_GROUND_Z_FOR_3D_COORD", "SET_ENTITY_COORDS_NO_OFFSET", "REQUEST_COLLISION_AT_COORD", "CREATE_VEHICLE",
  "SET_PED_INTO_VEHICLE", "SET_VEHICLE_FIXED", "SET_VEHICLE_DIRT_LEVEL", "SET_ENTITY_INVINCIBLE",
  "SET_VEHICLE_ON_GROUND_PROPERLY", "SET_VEHICLE_CUSTOM_PRIMARY_COLOUR", "SET_VEHICLE_CUSTOM_SECONDARY_COLOUR",
  "SET_VEHICLE_NUMBER_PLATE_TEXT", "SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE", "SET_VEHICLE_ENGINE_ON", "SET_CLOCK_TIME",
  "PAUSE_CLOCK", "SET_WEATHER_TYPE_NOW_PERSIST", "CLEAR_WEATHER_TYPE_PERSIST", "SET_TIME_SCALE", "DISPLAY_HUD",
  "DISPLAY_RADAR", "HIDE_HUD_AND_RADAR_THIS_FRAME", "GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS"}
local missing = {}
for _, n in ipairs(used) do if not native.exists(n) then missing[#missing + 1] = n end end
check("every command the trainer uses exists", #missing == 0, table.concat(missing, " "))

-- Player
N.SET_ENTITY_HEALTH(me(), 150)
choose("Player", "Heal") close()
check("Heal restores full health", N.GET_ENTITY_HEALTH(me()) == N.GET_ENTITY_MAX_HEALTH(me()),
  N.GET_ENTITY_HEALTH(me()) .. "/" .. N.GET_ENTITY_MAX_HEALTH(me()))
N.SET_PED_ARMOUR(me(), 0)
choose("Player", "Full armour") close()
check("Full armour", N.GET_PED_ARMOUR(me()) == 100, N.GET_PED_ARMOUR(me()))
choose("Player", "Invincible") close()
wait(100)
check("Invincible toggle is on", T.on.god == true)
check("Invincible applies", Nb.GET_PLAYER_INVINCIBLE(N.PLAYER_ID()))
choose("Player", "Invincible") close()
wait(100)
check("Invincible toggles off again", not Nb.GET_PLAYER_INVINCIBLE(N.PLAYER_ID()))
N.SET_PLAYER_WANTED_LEVEL(N.PLAYER_ID(), 2, false) N.SET_PLAYER_WANTED_LEVEL_NOW(N.PLAYER_ID(), false)
wait(500)
choose("Player", "Clear wanted level") close()
wait(500)
check("Clear wanted level", N.GET_PLAYER_WANTED_LEVEL(N.PLAYER_ID()) == 0, N.GET_PLAYER_WANTED_LEVEL(N.PLAYER_ID()))

-- Weapons
N.REMOVE_ALL_PED_WEAPONS(me(), true)
choose("Weapons", "Give every weapon") close()
local valid = 0
for _, n in ipairs(T.weapon_names) do if Nb.IS_WEAPON_VALID(joaat("WEAPON_" .. n)) then valid = valid + 1 end end
check("Give every weapon gives every valid weapon", T.last_given == valid, tostring(T.last_given) .. " of " .. valid)
check("the pistol is in the inventory", Nb.HAS_PED_GOT_WEAPON(me(), joaat("WEAPON_PISTOL"), false))
local dlc = Nb.IS_WEAPON_VALID(joaat("WEAPON_SPECIALCARBINE"))
if dlc then
  check("a DLC weapon (Special Carbine) is in the inventory", Nb.HAS_PED_GOT_WEAPON(me(), joaat("WEAPON_SPECIALCARBINE"), false))
else
  log("SKIP DLC weapon check: no DLC installed")
end

-- Vehicles: spawn inside, repair, paint
if not T.on.spawn_inside then choose("Vehicles", "Spawn inside") close() end
local car = dlc and "ZENTORNO" or "ADDER"
choose("Vehicles", "Spawn", "Super", car) close()
wait(1500)
local v = N.GET_VEHICLE_PED_IS_IN(me(), false)
check("spawns " .. car .. " with the player in it", Nb.IS_PED_IN_ANY_VEHICLE(me(), false) and
  (N.GET_ENTITY_MODEL(v) & 0xFFFFFFFF) == (joaat(car) & 0xFFFFFFFF))
N.SET_VEHICLE_BODY_HEALTH(v, 300.0)
N.SET_VEHICLE_DIRT_LEVEL(v, 15.0)
choose("Vehicles", "Repair") close()
check("Repair restores the body", Nf.GET_VEHICLE_BODY_HEALTH(v) >= 999.0, Nf.GET_VEHICLE_BODY_HEALTH(v))
check("Repair cleans it", Nf.GET_VEHICLE_DIRT_LEVEL(v) < 1.0, Nf.GET_VEHICLE_DIRT_LEVEL(v))
step_list({"Vehicles"}, "Paint", 2) close()   -- Black -> White -> Red
local r, g, b = native.ref(), native.ref(), native.ref()
N.GET_VEHICLE_CUSTOM_PRIMARY_COLOUR(v, r, g, b)
check("Paint: red", r:int() == 200 and g:int() == 20, r:int() .. "," .. g:int() .. "," .. b:int())
choose("Vehicles", "Plate: MODS") close()
check("plate text set", (Ns.GET_VEHICLE_NUMBER_PLATE_TEXT(v) or ""):find("MODS") ~= nil, Ns.GET_VEHICLE_NUMBER_PLATE_TEXT(v))

-- Teleport (in the car)
choose("Teleport", "Del Perro Pier") close()
wait(2000)
local x, y = Nv.GET_ENTITY_COORDS(me(), true)
local d = math.sqrt((x - (-1850.0)) ^ 2 + (y - (-1231.0)) ^ 2)
check("Teleport to Del Perro Pier", d < 30.0, string.format("%.1f m away", d))
local _, _, z = Nv.GET_ENTITY_COORDS(me(), true)
check("lands near the ground, not in the air", z > 0.0 and z < 60.0, string.format("z %.1f", z))

-- World
local time_item
for _, it in ipairs(T.menus.world.items) do if it.label == "Time" then time_item = it end end
step_list({"World"}, "Time", 9) close()  -- 13 (12:00) -> 22 (21:00)
check("the Time list moved 9 steps", time_item.index == 22, time_item.index)
check("Time list sets the clock to the chosen hour", N.GET_CLOCK_HOURS() == time_item.index - 1,
  N.GET_CLOCK_HOURS() .. " for " .. time_item.values[time_item.index])
step_list({"World"}, "Weather", 6) close() -- CLEAR -> RAIN
choose("World", "Weather back to normal") close()

local inside_item
for _, it in ipairs(T.menus.vehicles.items) do if it.label == "Spawn inside" then inside_item = it end end
local before = T.on.spawn_inside
choose("Vehicles", "Spawn inside") close()  -- back off (the trainer saves it: storage)
check("a toggle flips its setting", T.on.spawn_inside == not before and inside_item.value == T.on.spawn_inside,
  tostring(before) .. " -> " .. tostring(T.on.spawn_inside) .. " (menu shows " .. tostring(inside_item.value) .. ")")
if T.on.spawn_inside then choose("Vehicles", "Spawn inside") close() end
log("trainer test done: " .. failures .. " failure(s)")
