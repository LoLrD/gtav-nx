-- trainer.lua: Mods Trainer, an original example trainer for the Lua host.
--
-- By pm-rxtech for gtav-recomp, GPL-3.0. It opens from the port's Mods tab (L + R + Minus).
--   Player     heal, armour, wanted level, and toggles: invincible, never wanted, fast run/swim,
--              super jump, silent
--   Weapons    every weapon this game has (installed DLC weapons included), infinite ammo, remove all
--   Vehicles   spawn by category (DLC models listed when installed), repair, clean, flip, paint,
--              plate, and toggles: invincible vehicle, spawn inside, keep engine on
--   Teleport   to the map waypoint, or to landmarks
--   World      time of day, freeze time, weather, slow motion, HUD and radar
-- Toggles are remembered between sessions (storage).

local Menu = require("menu")
local T = require("trainer_shared")  -- shared state, for the test

local config = {menu_key = "F4"}

--- helpers ----------------------------------------------------------------------------------------

local function me() return N.PLAYER_PED_ID() end
local function player() return N.PLAYER_ID() end
local function u32(h) return h & 0xFFFFFFFF end

local function notify(text)
  N.BEGIN_TEXT_COMMAND_THEFEED_POST("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text)
  N.END_TEXT_COMMAND_THEFEED_POST_TICKER(false, false)
end

local function current_vehicle()
  local p = me()
  if not Nb.IS_PED_IN_ANY_VEHICLE(p, false) then return nil end
  return N.GET_VEHICLE_PED_IS_IN(p, false)
end

local function load_model(hash, ms)
  if not (Nb.IS_MODEL_IN_CDIMAGE(hash) and Nb.IS_MODEL_A_VEHICLE(hash)) then return false end
  N.REQUEST_MODEL(hash)
  local t0 = game.time()
  while not Nb.HAS_MODEL_LOADED(hash) do
    if game.time() - t0 > (ms or 5000) then return false end
    wait(0)
  end
  return true
end

-- Toggles: a value per name, saved, applied every frame by the loop at the bottom.
local on = {}
local function toggle(menu, label, name, after)
  on[name] = storage.get(name, false)
  menu:Toggle(label, on[name], function(v)
    on[name] = v
    storage.set(name, v)
    if after then after(v) end
  end)
end

--- Player -----------------------------------------------------------------------------------------

local player_menu = Menu.new("Player", "PLAYER")
player_menu:Action("Heal", function()
  local p = me()
  N.SET_ENTITY_HEALTH(p, N.GET_ENTITY_MAX_HEALTH(p))
  notify("Healed")
end)
player_menu:Action("Full armour", function() N.SET_PED_ARMOUR(me(), 100) notify("Armour on") end)
player_menu:Action("Clear wanted level", function() N.CLEAR_PLAYER_WANTED_LEVEL(player()) end)
local wanted_item = player_menu:List("Wanted level to set", {"1", "2", "3", "4", "5"}, 1, nil)
player_menu:Action("Apply wanted level", function()
  local level = wanted_item.index
  N.SET_PLAYER_WANTED_LEVEL(player(), level, false)
  N.SET_PLAYER_WANTED_LEVEL_NOW(player(), false)
end)
toggle(player_menu, "Invincible", "god", function(v) if not v then N.SET_PLAYER_INVINCIBLE(player(), false) end end)
toggle(player_menu, "Never wanted", "never_wanted", function(v) if not v then N.SET_MAX_WANTED_LEVEL(5) end end)
toggle(player_menu, "Fast run", "fast_run", function(v) if not v then N.SET_RUN_SPRINT_MULTIPLIER_FOR_PLAYER(player(), 1.0) end end)
toggle(player_menu, "Fast swim", "fast_swim", function(v) if not v then N.SET_SWIM_MULTIPLIER_FOR_PLAYER(player(), 1.0) end end)
toggle(player_menu, "Super jump", "super_jump")
toggle(player_menu, "Silent (police hear less)", "silent", function(v) if not v then N.SET_PLAYER_NOISE_MULTIPLIER(player(), 1.0) end end)

--- Weapons ----------------------------------------------------------------------------------------

-- Every weapon name the game might know; the ones this game (and its installed DLC) doesn't have
-- are skipped (IS_WEAPON_VALID).
local weapon_names = {
  -- melee
  "KNIFE", "NIGHTSTICK", "HAMMER", "BAT", "CROWBAR", "GOLFCLUB", "BOTTLE", "DAGGER", "KNUCKLE",
  -- pistols
  "PISTOL", "COMBATPISTOL", "APPISTOL", "PISTOL50", "SNSPISTOL", "HEAVYPISTOL", "VINTAGEPISTOL",
  "MARKSMANPISTOL", "FLAREGUN", "STUNGUN",
  -- machine guns
  "MICROSMG", "SMG", "ASSAULTSMG", "COMBATPDW", "GUSENBERG", "MG", "COMBATMG",
  -- rifles
  "ASSAULTRIFLE", "CARBINERIFLE", "ADVANCEDRIFLE", "SPECIALCARBINE", "BULLPUPRIFLE",
  -- shotguns
  "PUMPSHOTGUN", "SAWNOFFSHOTGUN", "ASSAULTSHOTGUN", "BULLPUPSHOTGUN", "HEAVYSHOTGUN", "MUSKET",
  -- snipers
  "SNIPERRIFLE", "HEAVYSNIPER", "MARKSMANRIFLE",
  -- heavy
  "GRENADELAUNCHER", "RPG", "MINIGUN", "HOMINGLAUNCHER", "FIREWORK",
  -- thrown and other
  "GRENADE", "STICKYBOMB", "PROXMINE", "SMOKEGRENADE", "BZGAS", "MOLOTOV", "SNOWBALL",
  "PETROLCAN", "FIREEXTINGUISHER",
}
T.weapon_names = weapon_names

local weapons_menu = Menu.new("Weapons", "WEAPONS")
weapons_menu:Action("Give every weapon", function()
  local p, given = me(), 0
  for _, name in ipairs(weapon_names) do
    local h = joaat("WEAPON_" .. name)
    if Nb.IS_WEAPON_VALID(h) then
      N.GIVE_WEAPON_TO_PED(p, h, 9999, false, false)
      given = given + 1
    end
  end
  N.GIVE_WEAPON_TO_PED(p, joaat("GADGET_PARACHUTE"), 1, false, false)
  T.last_given = given
  notify(given .. " weapons")
end)
weapons_menu:Action("Remove all weapons", function() N.REMOVE_ALL_PED_WEAPONS(me(), true) end)
toggle(weapons_menu, "Infinite ammo", "infinite_ammo",
  function(v) if not v then N.SET_PED_INFINITE_AMMO_CLIP(me(), false) end end)

--- Vehicles ---------------------------------------------------------------------------------------

local vehicle_groups = {
  {"Super", {"ADDER", "ENTITYXF", "INFERNUS", "VACCA", "BULLET", "CHEETAH", "VOLTIC", "TURISMOR",
    "ZENTORNO", "T20", "OSIRIS"}},
  {"Sports", {"BANSHEE", "COMET2", "ELEGY2", "FELTZER2", "FUTO", "NINEF", "SULTAN", "SURANO",
    "MASSACRO", "JESTER", "ALPHA", "KURUMA", "KURUMA2"}},
  {"Classics", {"JB700", "STINGER", "MONROE", "ZTYPE", "BTYPE", "CASCO", "COQUETTE3", "FELTZER3"}},
  {"Muscle", {"DOMINATOR", "GAUNTLET", "SABREGT", "VIGERO", "PHOENIX", "VIRGO"}},
  {"Sedans and SUVs", {"SCHAFTER2", "ORACLE", "FELON", "BALLER", "GRANGER", "HUNTLEY", "WINDSOR"}},
  {"Off-road", {"SANDKING", "MESA", "BIFTA", "DUNE", "BLAZER", "MONSTER", "INSURGENT", "TECHNICAL"}},
  {"Motorcycles", {"BATI", "AKUMA", "HAKUCHOU", "SANCHEZ", "LECTRO", "ENDURO"}},
  {"Emergency", {"POLICE", "POLICE2", "SHERIFF", "FBI", "AMBULANCE", "FIRETRUK", "RIOT"}},
  {"Military", {"RHINO", "BARRACKS", "CRUSADER"}},
  {"Helicopters", {"BUZZARD", "MAVERICK", "POLMAV", "FROGGER", "CARGOBOB", "VALKYRIE", "SAVAGE"}},
  {"Planes", {"LAZER", "CUBAN800", "DUSTER", "VELUM", "LUXOR2", "BESRA", "HYDRA"}},
  {"Boats", {"SEASHARK", "JETMAX", "SPEEDER", "MARQUIS", "SUBMERSIBLE"}},
}
T.vehicle_groups = vehicle_groups

local function spawn(name)
  local h = joaat(name)
  if not load_model(h) then notify(name .. ": not in this game") return nil end
  local p = me()
  local old = current_vehicle()
  local x, y, z = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(old or p, 0.0, 6.0, 0.5)
  local v = N.CREATE_VEHICLE(h, x, y, z, Nf.GET_ENTITY_HEADING(p), false, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  if v == 0 then notify(name .. ": couldn't spawn") return nil end
  N.SET_VEHICLE_ON_GROUND_PROPERLY(v)
  if on.spawn_inside then N.SET_PED_INTO_VEHICLE(p, v, -1) end
  if old and on.spawn_inside then
    local r = native.ref(old)
    N.SET_VEHICLE_AS_NO_LONGER_NEEDED(r)
  end
  T.last_spawned = v
  return v
end
T.spawn = spawn

local vehicles_menu = Menu.new("Vehicles", "VEHICLES")
local spawn_menu = Menu.new("Spawn", "CATEGORIES")
for _, g in ipairs(vehicle_groups) do
  local sub = Menu.new(g[1], "SPAWN")
  for _, name in ipairs(g[2]) do sub:Action(name, function() spawn(name) end) end
  spawn_menu:Submenu(g[1], sub)
end
vehicles_menu:Submenu("Spawn", spawn_menu)
toggle(vehicles_menu, "Spawn inside", "spawn_inside")
local function with_vehicle(fn)
  return function()
    local v = current_vehicle()
    if not v then notify("Not in a vehicle") return end
    fn(v)
  end
end
vehicles_menu:Action("Repair", with_vehicle(function(v) N.SET_VEHICLE_FIXED(v) N.SET_VEHICLE_DIRT_LEVEL(v, 0.0) end))
vehicles_menu:Action("Clean", with_vehicle(function(v) N.SET_VEHICLE_DIRT_LEVEL(v, 0.0) end))
vehicles_menu:Action("Flip upright", with_vehicle(function(v) N.SET_VEHICLE_ON_GROUND_PROPERLY(v) end))
local paints = {
  {"Black", 10, 10, 10}, {"White", 240, 240, 240}, {"Red", 200, 20, 20}, {"Blue", 20, 60, 200},
  {"Green", 20, 160, 60}, {"Yellow", 240, 200, 20}, {"Orange", 240, 120, 20}, {"Purple", 120, 40, 180},
}
local paint_names = {}
for i, c in ipairs(paints) do paint_names[i] = c[1] end
vehicles_menu:List("Paint", paint_names, 1, function(_, i)
  local v = current_vehicle()
  if not v then return end
  local c = paints[i]
  N.SET_VEHICLE_CUSTOM_PRIMARY_COLOUR(v, c[2], c[3], c[4])
  N.SET_VEHICLE_CUSTOM_SECONDARY_COLOUR(v, c[2], c[3], c[4])
end)
vehicles_menu:Action("Plate: MODS", with_vehicle(function(v) N.SET_VEHICLE_NUMBER_PLATE_TEXT(v, "MODS") end))
toggle(vehicles_menu, "Invincible vehicle", "car_god")
toggle(vehicles_menu, "Keep engine running", "engine_on")
toggle(vehicles_menu, "Stay on bikes", "stay_on_bike",
  function(v) if not v then N.SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(me(), 0) end end)

--- Teleport ---------------------------------------------------------------------------------------

-- Finds the ground under x, y by asking for the ground height from a few heights down.
local function teleport(x, y, z_hint)
  local p = me()
  local target = current_vehicle() or p
  local z = z_hint or 1000.0
  local ground = native.ref()
  for _, h in ipairs({1000.0, 800.0, 600.0, 400.0, 200.0, 100.0, 50.0, 25.0}) do
    N.SET_ENTITY_COORDS_NO_OFFSET(target, x, y, h, false, false, false)
    N.REQUEST_COLLISION_AT_COORD(x, y, h)
    wait(50)
    if Nb.GET_GROUND_Z_FOR_3D_COORD(x, y, h, ground) then z = ground:float() + 1.0 break end
  end
  N.SET_ENTITY_COORDS_NO_OFFSET(target, x, y, z, false, false, false)
  T.last_teleport = {x, y, z}
end
T.teleport = teleport

local places = {
  {"Los Santos airport", -1336.0, -3044.0}, {"Del Perro Pier", -1850.0, -1231.0},
  {"Vinewood sign", 711.0, 1198.0}, {"Maze Bank roof", -75.0, -819.0, 327.0},
  {"Mount Chiliad", 501.0, 5604.0}, {"Sandy Shores airfield", 1747.0, 3273.0},
  {"Paleto Bay", -276.0, 6226.0}, {"Fort Zancudo (restricted)", -2047.0, 3132.0},
  {"Observatory", -425.0, 1123.0},
}
T.places = places
local teleport_menu = Menu.new("Teleport", "PLACES")
teleport_menu:Action("Map waypoint", function()
  local blip = N.GET_FIRST_BLIP_INFO_ID(8)
  if not Nb.DOES_BLIP_EXIST(blip) then notify("No waypoint on the map") return end
  local x, y = Nv.GET_BLIP_INFO_ID_COORD(blip)
  teleport(x, y)
end)
for _, pl in ipairs(places) do teleport_menu:Action(pl[1], function() teleport(pl[2], pl[3], pl[4]) end) end

--- World ------------------------------------------------------------------------------------------

local world_menu = Menu.new("World", "WORLD")
local hours = {}
for h = 0, 23 do hours[#hours + 1] = string.format("%02d:00", h) end
world_menu:List("Time", hours, 13, function(_, i) N.SET_CLOCK_TIME(i - 1, 0, 0) end)
toggle(world_menu, "Freeze time", "freeze_time", function(v) N.PAUSE_CLOCK(v) end)
local weathers = {"CLEAR", "EXTRASUNNY", "CLOUDS", "OVERCAST", "SMOG", "FOGGY", "RAIN", "THUNDER",
  "CLEARING", "SNOWLIGHT", "XMAS"}
T.weathers = weathers
world_menu:List("Weather", weathers, 1, function(w) N.SET_WEATHER_TYPE_NOW_PERSIST(w) end)
world_menu:Action("Weather back to normal", function() N.CLEAR_WEATHER_TYPE_PERSIST() end)
toggle(world_menu, "Slow motion", "slow_mo", function(v) N.SET_TIME_SCALE(v and 0.4 or 1.0) end)
toggle(world_menu, "Hide HUD and radar", "no_hud", function(v)
  N.DISPLAY_HUD(not v)
  N.DISPLAY_RADAR(not v)
end)

--- main menu and loop -----------------------------------------------------------------------------

local main = Menu.new("Mods Trainer", "MAIN")
main:Submenu("Player", player_menu)
main:Submenu("Weapons", weapons_menu)
main:Submenu("Vehicles", vehicles_menu)
main:Submenu("Teleport", teleport_menu)
main:Submenu("World", world_menu)
T.menus = {main = main, player = player_menu, weapons = weapons_menu, vehicles = vehicles_menu,
  spawn = spawn_menu, teleport = teleport_menu, world = world_menu}
T.on = on
T.config = config

-- Saved world toggles take effect at start.
if on.freeze_time then N.PAUSE_CLOCK(true) end
if on.slow_mo then N.SET_TIME_SCALE(0.4) end

local function apply()
  local p, pl = me(), player()
  if on.god then N.SET_PLAYER_INVINCIBLE(pl, true) end
  if on.never_wanted then
    N.CLEAR_PLAYER_WANTED_LEVEL(pl)
    N.SET_MAX_WANTED_LEVEL(0)
  end
  if on.fast_run then N.SET_RUN_SPRINT_MULTIPLIER_FOR_PLAYER(pl, 1.49) end
  if on.fast_swim then N.SET_SWIM_MULTIPLIER_FOR_PLAYER(pl, 1.49) end
  if on.super_jump then N.SET_SUPER_JUMP_THIS_FRAME(pl) end
  if on.silent then N.SET_PLAYER_NOISE_MULTIPLIER(pl, 0.0) end
  if on.infinite_ammo then N.SET_PED_INFINITE_AMMO_CLIP(p, true) end
  if on.stay_on_bike then N.SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE(p, 1) end
  if on.no_hud then N.HIDE_HUD_AND_RADAR_THIS_FRAME() end
  local v = current_vehicle()
  if v then
    if on.car_god then
      N.SET_ENTITY_INVINCIBLE(v, true)
      N.SET_VEHICLE_FIXED(v)
    end
    if on.engine_on then N.SET_VEHICLE_ENGINE_ON(v, true, true) end
  end
end

local last_error = 0
function tick()
  local ok, err = pcall(apply)
  if not ok and game.time() - last_error > 5000 then
    last_error = game.time()
    log("toggle failed: " .. tostring(err))
  end
  Menu.Update(config.menu_key, main)
end
