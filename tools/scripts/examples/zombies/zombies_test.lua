-- zombies_test.lua: drives the GTAZ zombies menu with injected keys and checks the results.
-- Needs --gtav_scripts_test=true, zombies.lua in scripts/ and lib/zombies_shared.lua in scripts/lib/.
-- Run it on its own (not together with fuel_test.lua / speedo_test.lua). Logs PASS/FAIL lines.
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)

local Z = require("zombies_shared")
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
-- Moves the open menu's highlight to item n with Up/Down.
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
    wait(100)
  end
  return cond()
end
local function me() return N.PLAYER_PED_ID() end
local function dist(a, b)
  local ax, ay, az = Nv.GET_ENTITY_COORDS(a, true)
  local bx, by, bz = Nv.GET_ENTITY_COORDS(b, true)
  return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2 + (az - bz) ^ 2)
end
-- The nearest live tracked zombie: handle, record, distance.
local function nearest_zombie()
  local best, rec, bd = 0, nil, math.huge
  for ped, zr in pairs(Z.zombies or {}) do
    if Nb.DOES_ENTITY_EXIST(ped) and not Nb.IS_ENTITY_DEAD(ped) then
      local d = dist(ped, me())
      if d < bd then best, rec, bd = ped, zr, d end
    end
  end
  return best, rec, bd
end
local function open_menu()
  if Menu.Active() ~= "zombies" then press(Z.settings and Z.settings.menu_key or "O") end
  return Menu.Active() == "zombies"
end
local function close_menu()
  if Menu.Active() == "zombies" then press(Z.settings.menu_key) end
end

wait(8000)
if not check("zombies.lua is running (lib/zombies_shared.lua shared state)", Z.set_enabled ~= nil and Z.menu ~= nil) then
  log("zombies test aborted")
  return
end
N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), true)
if Z.enabled then Z.set_enabled(false) wait(500) end

-- 1. Turn zombie mode on through the menu.
check("menu opens with " .. Z.settings.menu_key, open_menu(), Menu.Active())
goto_item(Z.menu, 1)
press("Return")
wait(300)
check("zombie mode on from the menu", Z.enabled == true)
close_menu()

-- 2. Zombies appear (ambient spawns and/or infected peds).
check("zombies appear within 20 s", wait_for(function() return (Z.count or 0) > 0 end, 20000), Z.count)
local zped, zrec, zd = nearest_zombie()
check("a zombie exists nearby", zped ~= 0 and zd < 250.0, string.format("handle %d at %.1f m", zped, zd))
if zped ~= 0 then
  check("zombie is in the infected relationship group", N.GET_PED_RELATIONSHIP_GROUP_HASH(zped) == Z.group,
    N.GET_PED_RELATIONSHIP_GROUP_HASH(zped) .. " vs " .. tostring(Z.group))
end
local pgroup = N.GET_PED_RELATIONSHIP_GROUP_HASH(me())
check("infected hate the player (5)", N.GET_RELATIONSHIP_BETWEEN_GROUPS(Z.group, pgroup) == 5,
  N.GET_RELATIONSHIP_BETWEEN_GROUPS(Z.group, pgroup))
check("the player hates the infected (5)", N.GET_RELATIONSHIP_BETWEEN_GROUPS(pgroup, Z.group) == 5,
  N.GET_RELATIONSHIP_BETWEEN_GROUPS(pgroup, Z.group))
check("wanted level is off (no cops)", N.GET_PLAYER_WANTED_LEVEL(N.PLAYER_ID()) == 0)

-- 3. "Spawn zombie nearby": it hears the player and comes for them.
open_menu()
goto_item(Z.menu, 2)
press("Return")
close_menu()
local near_ok = wait_for(function() local _, _, d = nearest_zombie() return d < 15.0 end, 8000)
zped, zrec, zd = nearest_zombie()
check("spawned zombie within 15 m", near_ok, string.format("%.1f m", zd))
local chasing = wait_for(function()
  local _, r = nearest_zombie()
  return r and (r.state == "chase" or r.state == "attack") and r.target == me()
end, 6000)
zped, zrec, zd = nearest_zombie()
check("nearby zombie chases/attacks the player", chasing, zrec and (zrec.state .. string.format(" at %.1f m", zd)))

-- 4. Kill counter: the player kills the nearest zombie. A bullet that starts inside the ped's
-- capsule (the first version shot straight down from above its head) doesn't hit, so the shots come
-- from 1.5 m in front of the zombie towards its chest, owned by the player; the zombie is brought
-- down to 110 health so one hit kills, and if bullets still miss the player ped itself is tasked to
-- shoot (TASK_SHOOT_AT_ENTITY), which is a real player kill either way.
local kills0 = Z.stats.kills
zped = nearest_zombie()
if zped ~= 0 then
  local pistol = joaat("WEAPON_PISTOL")
  N.GIVE_WEAPON_TO_PED(me(), pistol, 250, false, true)
  N.SET_ENTITY_HEALTH(zped, 110)
  for i = 1, 10 do
    if Nb.IS_ENTITY_DEAD(zped) or not Nb.DOES_ENTITY_EXIST(zped) then break end
    local zx, zy, zz = Nv.GET_ENTITY_COORDS(zped, true)
    local px, py = Nv.GET_ENTITY_COORDS(me(), true)
    local dx, dy = px - zx, py - zy
    local l = math.max(0.01, math.sqrt(dx * dx + dy * dy))
    local fx, fy = zx + dx / l * 1.5, zy + dy / l * 1.5
    N.SHOOT_SINGLE_BULLET_BETWEEN_COORDS(fx, fy, zz + 0.3, zx, zy, zz + 0.2, 200, true, pistol, me(), true, false, -1.0)
    if i == 4 then N.TASK_SHOOT_AT_ENTITY(me(), zped, 4000, joaat("FIRING_PATTERN_FULL_AUTO")) end
    wait(i < 4 and 200 or 500)
  end
  N.CLEAR_PED_TASKS(me())
  check("zombie killed by the player's shots", Nb.IS_ENTITY_DEAD(zped) or not Nb.DOES_ENTITY_EXIST(zped),
    "health " .. (Nb.DOES_ENTITY_EXIST(zped) and N.GET_ENTITY_HEALTH(zped) or -1))
  check("kill counter counts it", wait_for(function() return Z.stats.kills > kills0 end, 2000), kills0 .. " -> " .. Z.stats.kills)
end

-- 5. A horde from the menu.
open_menu()
goto_item(Z.menu, 3)
press("Return")
close_menu()
check("horde started", wait_for(function() return (Z.hordes or 0) > 0 end, 5000), tostring(Z.hordes) .. " (" .. tostring(Z.horde_note) .. ")")
check("horde members materialise", wait_for(function() return (Z.horde_alive or 0) > 0 end, 20000),
  "alive " .. tostring(Z.horde_alive) .. ", alive+queued " .. tostring(Z.horde_members))

-- 6. Turn it off: everything is removed and cops come back.
open_menu()
goto_item(Z.menu, 1)
press("Return")
close_menu()
wait(500)
check("zombie mode off from the menu", Z.enabled == false)
check("all zombies removed", (Z.count or 0) == 0, Z.count)
local _, _, after = nearest_zombie()
check("no tracked zombie left in the world", after == math.huge)

N.SET_PLAYER_INVINCIBLE(N.PLAYER_ID(), false)
log(string.format("zombies test done: %d failure(s)", fails))
