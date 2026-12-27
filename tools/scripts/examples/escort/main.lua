-- escort.lua: Escort, an original example mod for the Lua host: hire armed bodyguards.
--
-- The menu opens from the port's Mods tab (L + R + Minus).
--   Hire        up to 7 guards: pick a team and a weapon first
--   Orders      follow me, hold this position, and attack: aim at someone and press D-pad Right
--   Options     invincible guards, map blips (saved between sessions)
-- Guards are in your group: they follow you on foot and get into your vehicle with you, and they
-- fight whoever attacks you.
-- By pm-rxtech for gtav-recomp, GPL-3.0; changed for gtav-nx: the attack order is on the controller.

local Menu = require("menu")
local E = require("escort_shared")  -- shared state, for the test

local config = {menu_key = "J", attack_key = "B", max_guards = 7}
E.config = config

local teams = {
  {"Bodyguards", "S_M_M_HIGHSEC_01"}, {"SWAT", "S_M_Y_SWAT_01"}, {"Marines", "S_M_Y_MARINE_01"},
  {"Merryweather", "S_M_Y_BLACKOPS_01"}, {"Families", "G_M_Y_FAMCA_01"},
}
local weapons = {
  {"Pistol", "WEAPON_PISTOL"}, {"SMG", "WEAPON_SMG"}, {"Carbine", "WEAPON_CARBINERIFLE"},
  {"Shotgun", "WEAPON_PUMPSHOTGUN"}, {"Machine gun", "WEAPON_COMBATMG"},
}
E.teams, E.weapons = teams, weapons

--- helpers ----------------------------------------------------------------------------------------

local function me() return N.PLAYER_PED_ID() end
local function player() return N.PLAYER_ID() end
local function now() return game.time() end
local function notify(text)
  N.BEGIN_TEXT_COMMAND_THEFEED_POST("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text)
  N.END_TEXT_COMMAND_THEFEED_POST_TICKER(false, false)
end
local function load_model(name)
  local h = joaat(name)
  if not Nb.IS_MODEL_IN_CDIMAGE(h) then return nil end
  N.REQUEST_MODEL(h)
  local t0 = now()
  while not Nb.HAS_MODEL_LOADED(h) do
    if now() - t0 > 5000 then return nil end
    wait(0)
  end
  return h
end

local on, choice = {}, {}
local function setting(menu, label, name, default, after)
  on[name] = storage.get(name, default)
  menu:Toggle(label, on[name], function(v) on[name] = v storage.set(name, v) if after then after(v) end end)
end
E.on = on

--- the guards -------------------------------------------------------------------------------------

local guards = {}  -- {ped, blip}
E.guards = guards
E.mode = "follow"

local function group() return N.GET_PLAYER_GROUP(player()) end

local function set_blip(g)
  if on.blips and not g.blip then
    g.blip = N.ADD_BLIP_FOR_ENTITY(g.ped)
    N.SET_BLIP_COLOUR(g.blip, 3)
    N.SET_BLIP_SCALE(g.blip, 0.7)
  elseif not on.blips and g.blip then
    N.REMOVE_BLIP(native.ref(g.blip))
    g.blip = nil
  end
end

local function hire()
  if #guards >= config.max_guards then notify("You can have " .. config.max_guards .. " guards") return nil end
  local team = teams[choice.team or 1]
  local h = load_model(team[2])
  if not h then notify(team[1] .. ": not in this game") return nil end
  local p = me()
  local angle = (#guards / config.max_guards) * 2.0 * math.pi
  local x, y, z = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(p, math.sin(angle) * 2.5, -1.5 - math.cos(angle) * 1.5, 0.0)
  local ped = N.CREATE_PED(4, h, x, y, z, Nf.GET_ENTITY_HEADING(p), true, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  if ped == 0 then return nil end
  local grp = group()
  N.SET_PED_AS_GROUP_MEMBER(ped, grp)
  N.SET_PED_NEVER_LEAVES_GROUP(ped, true)
  N.SET_GROUP_SEPARATION_RANGE(grp, 9999.0)
  N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, N.GET_PED_RELATIONSHIP_GROUP_HASH(p))
  N.GIVE_WEAPON_TO_PED(ped, joaat(weapons[choice.weapon or 3][2]), 9999, false, true)
  N.SET_PED_ARMOUR(ped, 100)
  N.SET_PED_ACCURACY(ped, 60)
  N.SET_PED_COMBAT_ABILITY(ped, 2)
  N.SET_PED_COMBAT_RANGE(ped, 2)
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 46, true)   -- always fight, never flee
  N.SET_PED_FLEE_ATTRIBUTES(ped, 0, false)
  N.SET_PED_CAN_SWITCH_WEAPON(ped, true)
  N.SET_PED_KEEP_TASK(ped, true)
  if on.invincible then N.SET_ENTITY_INVINCIBLE(ped, true) end
  local g = {ped = ped}
  guards[#guards + 1] = g
  set_blip(g)
  return ped
end
E.hire = hire

local function dismiss(g)
  if g.blip then N.REMOVE_BLIP(native.ref(g.blip)) g.blip = nil end
  if Nb.DOES_ENTITY_EXIST(g.ped) then
    N.REMOVE_PED_FROM_GROUP(g.ped)
    N.SET_ENTITY_INVINCIBLE(g.ped, false)
    N.CLEAR_PED_TASKS(g.ped)
    N.TASK_WANDER_STANDARD(g.ped, 10.0, 10)
    N.SET_PED_AS_NO_LONGER_NEEDED(native.ref(g.ped))
  end
end
local function dismiss_all()
  for i = #guards, 1, -1 do dismiss(guards[i]) table.remove(guards, i) end
end
E.dismiss_all = dismiss_all

local function follow()
  E.mode = "follow"
  local grp = group()
  for _, g in ipairs(guards) do
    if Nb.DOES_ENTITY_EXIST(g.ped) and not Nb.IS_ENTITY_DEAD(g.ped) then
      N.CLEAR_PED_TASKS(g.ped)
      N.SET_PED_AS_GROUP_MEMBER(g.ped, grp)
    end
  end
end
local function hold()
  E.mode = "hold"
  for _, g in ipairs(guards) do
    if Nb.DOES_ENTITY_EXIST(g.ped) and not Nb.IS_ENTITY_DEAD(g.ped) then
      N.REMOVE_PED_FROM_GROUP(g.ped)
      N.CLEAR_PED_TASKS(g.ped)
      N.TASK_GUARD_CURRENT_POSITION(g.ped, 12.0, 12.0, true)
    end
  end
end
local target_group  -- ESCORT_TARGET (made on the first attack order)
local function attack(target)
  if target == 0 or not Nb.DOES_ENTITY_EXIST(target) or not Nb.IS_ENTITY_A_PED(target) then return 0 end
  -- Group members ignore an order against someone neutral. The guards are in the player's
  -- relationship group, so put the target in our own group that the player's group hates both ways
  -- (the game's HATES_PLAYER group only hates the player: the player's side stays neutral to it).
  if not target_group then
    local ref = native.ref()
    N.ADD_RELATIONSHIP_GROUP("ESCORT_TARGET", ref)
    target_group = ref:int()
  end
  local mine = N.GET_PED_RELATIONSHIP_GROUP_HASH(N.PLAYER_PED_ID())
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, mine, target_group)   -- 5: hate
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, target_group, mine)
  N.SET_PED_RELATIONSHIP_GROUP_HASH(target, target_group)
  local n = 0
  for _, g in ipairs(guards) do
    if Nb.DOES_ENTITY_EXIST(g.ped) and not Nb.IS_ENTITY_DEAD(g.ped) and g.ped ~= target then
      N.CLEAR_PED_TASKS(g.ped)
      N.TASK_COMBAT_PED(g.ped, target, 0, 16)
      n = n + 1
    end
  end
  E.last_target = target
  return n
end
E.follow, E.hold, E.attack = follow, hold, attack

-- Dead guards are reported and released; the order key sends everyone at the aimed-at ped.
local function update()
  for i = #guards, 1, -1 do
    local g = guards[i]
    if not Nb.DOES_ENTITY_EXIST(g.ped) or Nb.IS_ENTITY_DEAD(g.ped) then
      dismiss(g)
      table.remove(guards, i)
      notify("A guard is down (" .. #guards .. " left)")
    else
      set_blip(g)
    end
  end
  if #guards > 0 and (key.pressed(config.attack_key) or pad.pressed("Right")) then
    local ref = native.ref()
    if Nb.GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(player(), ref) then
      local n = attack(ref:int())
      if n > 0 then notify("Guards: attack!") end
    end
  end
end

--- menu and loop ----------------------------------------------------------------------------------

local main = Menu.new("Escort", "BODYGUARDS")
local team_names, weapon_names = {}, {}
for i, t in ipairs(teams) do team_names[i] = t[1] end
for i, w in ipairs(weapons) do weapon_names[i] = w[1] end
choice.team = storage.get("team", 1)
choice.weapon = storage.get("weapon", 3)
main:List("Team", team_names, choice.team, function(_, i) choice.team = i storage.set("team", i) end)
main:List("Weapon", weapon_names, choice.weapon, function(_, i) choice.weapon = i storage.set("weapon", i) end)
main:Action("Hire a guard", function() if hire() then notify(#guards .. " guard(s)") end end)
main:Action("Hire four", function() for _ = 1, 4 do hire() end notify(#guards .. " guard(s)") end)
main:Action("Order: follow me", follow)
main:Action("Order: hold this position", hold)
main:Action("Dismiss everyone", dismiss_all)
setting(main, "Invincible guards", "invincible", false, function(v)
  for _, g in ipairs(guards) do N.SET_ENTITY_INVINCIBLE(g.ped, v) end
end)
setting(main, "Map blips", "blips", true)
E.menu = main

local last_error = 0
function tick()
  local ok, err = pcall(update)
  if not ok and now() - last_error > 5000 then last_error = now() log("update failed: " .. tostring(err)) end
  Menu.Update(config.menu_key, main)
end
