-- escort_test.lua: Escort's features, driven through its menu and functions and checked. Run alone
-- (with escort.lua and lib/escort_shared.lua) and --gtav_scripts_test=true. Logs PASS/FAIL lines and
-- "escort test done: N failure(s)".
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)
local Menu = require("menu")
local E = require("escort_shared")
local failures = 0
local function check(name, ok, detail)
  if not ok then failures = failures + 1 end
  log((ok and "PASS " or "FAIL ") .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
end
local function press(k) key.inject(k, true) wait(0) wait(0) key.inject(k, false) wait(150) end
local function me() return N.PLAYER_PED_ID() end
local function close()
  for _ = 1, 20 do if Menu.Active() ~= "escort" then return end press(E.config.menu_key) wait(200) end
end
local function menu_action(label, steps)
  close()
  press(E.config.menu_key)
  local m = E.menu
  for i, it in ipairs(m.items) do
    if it.label == label then
      local guard = 0
      while m.index ~= i and guard < 40 do press(m.index < i and "Down" or "Up") guard = guard + 1 end
    end
  end
  if steps then for _ = 1, steps do press("Right") end else press("Return") end
  close()
end
local function dist(a, b)
  local ax, ay, az = Nv.GET_ENTITY_COORDS(a, true)
  local bx, by, bz = Nv.GET_ENTITY_COORDS(b, true)
  return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2 + (az - bz) ^ 2)
end
local function wait_until(cond, ms) local t0 = game.time() while not cond() and game.time() - t0 < ms do wait(100) end return cond() end

while Nb.GET_IS_LOADING_SCREEN_ACTIVE() or not Nb.IS_SCREEN_FADED_IN() do wait(500) end
wait(65000)  -- past the input script's A presses for the autosave prompt (A also selects in menus)
check("escort.lua is running", E.menu ~= nil)
if not E.menu then log("escort test done: 1 failure(s)") return end
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), true)

local used = {"GET_PLAYER_GROUP", "SET_PED_AS_GROUP_MEMBER", "SET_PED_NEVER_LEAVES_GROUP", "SET_GROUP_SEPARATION_RANGE",
  "SET_PED_RELATIONSHIP_GROUP_HASH", "ADD_RELATIONSHIP_GROUP", "SET_RELATIONSHIP_BETWEEN_GROUPS", "GET_PED_RELATIONSHIP_GROUP_HASH", "SET_PED_COMBAT_RANGE",
  "SET_PED_COMBAT_ATTRIBUTES", "SET_PED_FLEE_ATTRIBUTES", "SET_PED_CAN_SWITCH_WEAPON", "SET_PED_KEEP_TASK",
  "REMOVE_PED_FROM_GROUP", "TASK_WANDER_STANDARD", "TASK_GUARD_CURRENT_POSITION", "TASK_COMBAT_PED",
  "GET_ENTITY_PLAYER_IS_FREE_AIMING_AT", "ADD_BLIP_FOR_ENTITY", "SET_BLIP_COLOUR", "SET_BLIP_SCALE", "REMOVE_BLIP",
  "SET_ENTITY_INVINCIBLE", "IS_PED_GROUP_MEMBER", "CLEAR_PED_TASKS"}
local missing = {}
for _, n in ipairs(used) do if not native.exists(n) then missing[#missing + 1] = n end end
check("every command Escort uses exists", #missing == 0, table.concat(missing, " "))

-- 1. Hire through the menu: SWAT with shotguns, then three more.
menu_action("Team", 1)       -- Bodyguards -> SWAT
menu_action("Weapon", 1)     -- Carbine -> Shotgun
menu_action("Hire a guard")
check("Hire a guard: one guard", #E.guards == 1, #E.guards)
local g1 = E.guards[1] and E.guards[1].ped or 0
check("the guard is SWAT", (N.GET_ENTITY_MODEL(g1) & 0xFFFFFFFF) == (joaat("S_M_Y_SWAT_01") & 0xFFFFFFFF))
check("the guard has a shotgun", Nb.HAS_PED_GOT_WEAPON(g1, joaat("WEAPON_PUMPSHOTGUN"), false))
check("the guard has armour", N.GET_PED_ARMOUR(g1) == 100, N.GET_PED_ARMOUR(g1))
check("the guard is in the player's group", Nb.IS_PED_GROUP_MEMBER(g1, N.GET_PLAYER_GROUP(N.PLAYER_ID())))
check("the guard has a map blip", E.guards[1].blip ~= nil and E.guards[1].blip ~= 0)
menu_action("Hire four")
check("Hire four: up to 5 guards", #E.guards == 5, #E.guards)
for _ = 1, 4 do E.hire() end
check("no more than 7 guards", #E.guards == 7, #E.guards)

-- 2. Following: the player moves 25 m away; the guards come along.
local px, py, pz = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me(), 0.0, 25.0, 0.0)
N.SET_ENTITY_COORDS(me(), px, py, pz, false, false, false, false)
check("guards follow the player (within 12 m in 20 s)", wait_until(function() return dist(g1, me()) < 12.0 end, 20000),
  string.format("%.1f m", dist(g1, me())))

-- 3. Hold position: the player moves away again; the guards stay.
menu_action("Order: hold this position")
check("order: hold (mode)", E.mode == "hold")
local gx, gy = Nv.GET_ENTITY_COORDS(g1, true)
px, py, pz = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me(), 0.0, 30.0, 0.0)
N.SET_ENTITY_COORDS(me(), px, py, pz, false, false, false, false)
wait(6000)
local hx, hy = Nv.GET_ENTITY_COORDS(g1, true)
check("holding guards stay put", math.sqrt((hx - gx) ^ 2 + (hy - gy) ^ 2) < 14.0,
  string.format("moved %.1f m", math.sqrt((hx - gx) ^ 2 + (hy - gy) ^ 2)))
menu_action("Order: follow me")
check("order: follow again", E.mode == "follow" and Nb.IS_PED_GROUP_MEMBER(g1, N.GET_PLAYER_GROUP(N.PLAYER_ID())))

-- 4. Attack: a hostile ped near the guards.
local h = joaat("G_M_Y_BALLAEAST_01")
N.REQUEST_MODEL(h)
wait_until(function() return Nb.HAS_MODEL_LOADED(h) end, 5000)
local ex, ey, ez = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(me(), 6.0, 8.0, 0.0)
local enemy = N.CREATE_PED(4, h, ex, ey, ez, 0.0, true, false)
N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
local n = E.attack(enemy)
check("attack orders every guard", n == #E.guards, n .. " of " .. #E.guards)
check("guards fight the target (in 10 s)", wait_until(function()
  return Nb.IS_ENTITY_DEAD(enemy) or Nb.IS_PED_IN_COMBAT(g1, enemy) end, 10000))
check("the target goes down (in 20 s)", wait_until(function() return Nb.IS_ENTITY_DEAD(enemy) end, 20000))

-- 5. Dismiss.
menu_action("Dismiss everyone")
check("Dismiss everyone", #E.guards == 0, #E.guards)
check("the dismissed guard left the group", not Nb.IS_PED_GROUP_MEMBER(g1, N.GET_PLAYER_GROUP(N.PLAYER_ID())))
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), false)
log("escort test done: " .. failures .. " failure(s)")
