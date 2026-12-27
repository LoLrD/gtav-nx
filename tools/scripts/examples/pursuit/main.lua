-- pursuit.lua: Pursuit, an original example mod for the Lua host: police chases with more going on.
--
-- The menu opens from the port's Mods tab (L + R + Minus).
--   Tougher police   cops get armour, better guns and aim as the wanted level rises
--   Spike strips     from 2 stars, laid across the road ahead of you; they burst your tyres
--   Roadblocks       from 3 stars, a police car across the road ahead with officers behind it
--   Surrender        at 1-2 stars, on foot and standing still near police, hold D-pad Right: hands up, a fine,
--                    and the wanted level is cleared
--   Chase HUD        time and top speed while wanted, and a summary when the chase ends
-- Settings are remembered between sessions (storage).
-- By pm-rxtech for gtav-recomp, GPL-3.0; changed for gtav-nx: surrender is on the controller.

local Menu = require("menu")
local P = require("pursuit_shared")  -- shared state, for the test

local config = {
  menu_key = "K",
  surrender_key = "L",
  surrender_hold_ms = 1500,
  spike_every_ms = 25000,      -- at most one spike strip this often
  roadblock_every_ms = 40000,  -- at most one roadblock this often
  ahead_m = 140.0,             -- how far ahead (along your heading) they are placed
  fine_per_star = 500,
}
P.config = config

--- helpers ----------------------------------------------------------------------------------------

local function me() return N.PLAYER_PED_ID() end
local function player() return N.PLAYER_ID() end
local function wanted() return N.GET_PLAYER_WANTED_LEVEL(player()) end
local function u32(h) return h & 0xFFFFFFFF end
local function now() return game.time() end

local function notify(text)
  N.BEGIN_TEXT_COMMAND_THEFEED_POST("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text)
  N.END_TEXT_COMMAND_THEFEED_POST_TICKER(false, false)
end
local function text(s, x, y, scale)
  N.SET_TEXT_FONT(4)
  N.SET_TEXT_SCALE(0.0, scale + 0.0)
  N.SET_TEXT_COLOUR(255, 255, 255, 230)
  N.SET_TEXT_OUTLINE()
  N.SET_TEXT_CENTRE(true)
  N.BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(s)
  N.END_TEXT_COMMAND_DISPLAY_TEXT(x + 0.0, y + 0.0)
end

local function load_model(name, ms)
  local h = joaat(name)
  if not Nb.IS_MODEL_IN_CDIMAGE(h) then return nil end
  N.REQUEST_MODEL(h)
  local t0 = now()
  while not Nb.HAS_MODEL_LOADED(h) do
    if now() - t0 > (ms or 4000) then return nil end
    wait(0)
  end
  return h
end

local function is_cop(ped)
  local t = N.GET_PED_TYPE(ped)
  return t == 6 or t == 27 or t == 29  -- cop, SWAT, army
end

-- A road point about `dist` metres ahead of the player, with the road's heading; nil when the
-- nearest road node is far from where we asked (the node search can return far-away nodes).
-- Road nodes are streamed: until the area's are loaded the search returns far-away ones, so ask for
-- them and try again later (nil now).
local function nodes_loaded(x, y, r)
  if Nb.ARE_NODES_LOADED_FOR_AREA(x - r, y - r, x + r, y + r) then return true end
  N.LOAD_ALL_PATH_NODES(true)
  return false
end
P.nodes_loaded = nodes_loaded
local function road_ahead(dist)
  local p = me()
  local x, y, z = Nv.GET_ENTITY_COORDS(p, true)
  local h = math.rad(Nf.GET_ENTITY_HEADING(p))
  local ax, ay = x - math.sin(h) * dist, y + math.cos(h) * dist
  if not nodes_loaded(ax, ay, 60.0) then return nil end
  local out, heading = native.ref(), native.ref()
  if not Nb.GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(ax, ay, z, out, heading, 1, 3.0, 0) then return nil end
  local nx, ny, nz = out:vec()
  if (nx - ax) ^ 2 + (ny - ay) ^ 2 > 40.0 ^ 2 then return nil end
  return nx, ny, nz, heading:float()
end
P.road_ahead = road_ahead

--- settings ---------------------------------------------------------------------------------------

local on = {}
local function setting(menu, label, name, default)
  on[name] = storage.get(name, default)
  menu:Toggle(label, on[name], function(v) on[name] = v storage.set(name, v) end)
end
P.on = on

--- tougher police ---------------------------------------------------------------------------------

local upgraded = {}  -- cop handle -> star level it was upgraded for
local function upgrade_cops(stars)
  local guns = {[1] = "WEAPON_PISTOL", [2] = "WEAPON_PISTOL", [3] = "WEAPON_SMG", [4] = "WEAPON_CARBINERIFLE",
    [5] = "WEAPON_CARBINERIFLE"}
  local n = 0
  for _, ped in ipairs(world.peds()) do
    if (upgraded[ped] or 0) < stars and not Nb.IS_PED_A_PLAYER(ped) and not Nb.IS_ENTITY_DEAD(ped) and is_cop(ped) then
      upgraded[ped] = stars
      N.SET_PED_ARMOUR(ped, math.min(100, 20 * stars))
      N.SET_PED_ACCURACY(ped, math.min(70, 25 + 10 * stars))
      N.SET_PED_COMBAT_ABILITY(ped, stars >= 3 and 2 or 1)
      N.GIVE_WEAPON_TO_PED(ped, joaat(guns[stars]), 300, false, stars >= 3)
      n = n + 1
    end
  end
  return n
end
P.upgrade_cops = upgrade_cops

--- spike strips and roadblocks --------------------------------------------------------------------

local spikes, blocks = {}, {}  -- {obj, x, y, z, t}; {veh, peds, t}
P.spikes, P.blocks = spikes, blocks

local function lay_spikes(x, y, z, heading)
  local h = load_model("p_ld_stinger_s")
  if not h then return nil end
  local obj = N.CREATE_OBJECT(h, x, y, z, true, true, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  if obj == 0 then return nil end
  N.SET_ENTITY_HEADING(obj, heading + 90.0)
  N.PLACE_OBJECT_ON_GROUND_PROPERLY(obj)
  spikes[#spikes + 1] = {obj = obj, x = x, y = y, z = z, t = now()}
  return obj
end
P.lay_spikes = lay_spikes

local function build_roadblock(x, y, z, heading)
  local car = load_model("POLICE")
  local cop = load_model("S_M_Y_COP_01")
  if not (car and cop) then return nil end
  local v = N.CREATE_VEHICLE(car, x, y, z, heading + 90.0, true, false)
  if v == 0 then return nil end
  N.SET_VEHICLE_ON_GROUND_PROPERLY(v)
  N.SET_VEHICLE_SIREN(v, true)
  local peds = {}
  local rad = math.rad(heading)
  for i, side in ipairs({-1.0, 1.0}) do
    -- behind the car (seen from the player coming along the road), one at each end
    local px = x + math.sin(rad) * 3.0 + math.cos(rad) * 2.5 * side
    local py = y - math.cos(rad) * 3.0 + math.sin(rad) * 2.5 * side
    local ped = N.CREATE_PED(6, cop, px, py, z, heading + 180.0, true, false)
    if ped ~= 0 then
      N.GIVE_WEAPON_TO_PED(ped, joaat(i == 1 and "WEAPON_PUMPSHOTGUN" or "WEAPON_CARBINERIFLE"), 200, false, true)
      N.SET_PED_ARMOUR(ped, 60)
      N.TASK_COMBAT_PED(ped, me(), 0, 16)
      peds[#peds + 1] = ped
    end
  end
  N.SET_MODEL_AS_NO_LONGER_NEEDED(car)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(cop)
  blocks[#blocks + 1] = {veh = v, peds = peds, t = now()}
  return v
end
P.build_roadblock = build_roadblock

local function release(handle, ped)
  if handle == 0 or not Nb.DOES_ENTITY_EXIST(handle) then return end
  local r = native.ref(handle)
  if ped then N.SET_PED_AS_NO_LONGER_NEEDED(r) else N.SET_ENTITY_AS_NO_LONGER_NEEDED(r) end
end
local function delete(handle)
  if handle == 0 or not Nb.DOES_ENTITY_EXIST(handle) then return end
  N.SET_ENTITY_AS_MISSION_ENTITY(handle, true, true)
  local r = native.ref(handle)
  N.DELETE_ENTITY(r)
end

-- Spikes burst the tyres of any car that rolls over them; old ones go after a minute.
local function update_spikes()
  local v = Nb.IS_PED_IN_ANY_VEHICLE(me(), false) and N.GET_VEHICLE_PED_IS_IN(me(), false) or 0
  for i = #spikes, 1, -1 do
    local s = spikes[i]
    if not Nb.DOES_ENTITY_EXIST(s.obj) or now() - s.t > 60000 then
      delete(s.obj)
      table.remove(spikes, i)
    elseif v ~= 0 then
      local x, y, z = Nv.GET_ENTITY_COORDS(v, true)
      local sx, sy, sz = Nv.GET_ENTITY_COORDS(s.obj, true)
      if (x - sx) ^ 2 + (y - sy) ^ 2 < 3.2 ^ 2 and math.abs(z - sz) < 2.0 then
        for _, wheel in ipairs({0, 1, 4, 5}) do N.SET_VEHICLE_TYRE_BURST(v, wheel, true, 1000.0) end
        P.tyres_burst = (P.tyres_burst or 0) + 1
      end
    end
  end
end
local function update_blocks(stars)
  for i = #blocks, 1, -1 do
    local b = blocks[i]
    if stars == 0 or now() - b.t > 90000 then
      release(b.veh)
      for _, ped in ipairs(b.peds) do release(ped, true) end
      table.remove(blocks, i)
    end
  end
end

--- surrender --------------------------------------------------------------------------------------

local surrender = {held_since = nil, active = false, t = 0}
P.surrender = surrender

local function cops_near(radius)
  local x, y, z = Nv.GET_ENTITY_COORDS(me(), true)
  local n = 0
  for _, ped in ipairs(world.peds()) do
    if is_cop(ped) and not Nb.IS_ENTITY_DEAD(ped) then
      local px, py, pz = Nv.GET_ENTITY_COORDS(ped, true)
      if (px - x) ^ 2 + (py - y) ^ 2 + (pz - z) ^ 2 < radius * radius then n = n + 1 end
    end
  end
  return n
end
P.cops_near = cops_near

-- The current character's cash stat (Michael, Franklin, Trevor).
local function cash_stat()
  local m = u32(N.GET_ENTITY_MODEL(me()))
  if m == u32(joaat("player_zero")) then return "SP0_TOTAL_CASH" end
  if m == u32(joaat("player_one")) then return "SP1_TOTAL_CASH" end
  if m == u32(joaat("player_two")) then return "SP2_TOTAL_CASH" end
end
local function charge(amount)
  local stat = cash_stat()
  if not stat then return 0 end
  local ref = native.ref()
  if not Nb.STAT_GET_INT(joaat(stat), ref, -1) then return 0 end
  local paid = math.min(amount, ref:int())
  N.STAT_SET_INT(joaat(stat), ref:int() - paid, true)
  return paid
end

local function give_up()
  local stars = wanted()
  N.CLEAR_PED_TASKS(me())
  N.CLEAR_PLAYER_WANTED_LEVEL(player())
  local paid = charge(config.fine_per_star * stars)
  surrender.active = false
  P.surrendered = (P.surrendered or 0) + 1
  notify(string.format("You gave yourself up. Fine: $%d", paid))
end
P.give_up = give_up

local function update_surrender(stars)
  local p = me()
  local in_vehicle, speed = Nb.IS_PED_IN_ANY_VEHICLE(p, false), Nf.GET_ENTITY_SPEED(p)
  local cops = (stars >= 1 and stars <= 2 and not in_vehicle) and cops_near(30.0) or 0
  local can = on.surrender and stars >= 1 and stars <= 2 and not in_vehicle and speed < 0.5 and cops > 0
  P.surrender_state = string.format("stars %d, in vehicle %s, speed %.2f, cops within 30 m %d, key %s",
    stars, tostring(in_vehicle), speed, cops, tostring(key.down(config.surrender_key)))
  if surrender.active then
    -- hands up until an officer is close (or a few seconds pass with police around)
    if stars == 0 then surrender.active = false N.CLEAR_PED_TASKS(p) return end
    if cops_near(5.0) > 0 or now() - surrender.t > 6000 then give_up() end
    return
  end
  if can and (key.down(config.surrender_key) or pad.down("Right")) then
    surrender.held_since = surrender.held_since or now()
    if now() - surrender.held_since > config.surrender_hold_ms then
      surrender.active, surrender.t, surrender.held_since = true, now(), nil
      N.TASK_HANDS_UP(p, -1, 0, -1, false)
      notify("Hands up. Wait for the police.")
    end
  else
    surrender.held_since = nil
  end
  if can and not surrender.active then
    N.BEGIN_TEXT_COMMAND_DISPLAY_HELP("STRING")
    N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME("Hold D-pad Right to give yourself up")
    N.END_TEXT_COMMAND_DISPLAY_HELP(0, false, true, -1)
  end
end

--- the chase --------------------------------------------------------------------------------------

local chase = {active = false, start = 0, top = 0, peak = 0, spikes = 0, blocks = 0}
P.chase = chase
local last_spike, last_block, last_upgrade = -1e9, -1e9, 0

local function end_chase(lost)
  local secs = (now() - chase.start) // 1000
  if on.summary and secs >= 5 then
    notify(string.format("%s after %d:%02d. Top speed %d km/h, %d star%s, %d spike strip%s, %d roadblock%s.",
      lost and "Chase over" or "Chase ended", secs // 60, secs % 60, math.floor(chase.top * 3.6),
      chase.peak, chase.peak == 1 and "" or "s", chase.spikes, chase.spikes == 1 and "" or "s",
      chase.blocks, chase.blocks == 1 and "" or "s"))
  end
  P.last_chase = {secs = secs, top = chase.top, peak = chase.peak, spikes = chase.spikes, blocks = chase.blocks}
  chase.active = false
end

local function update_chase()
  local stars = wanted()
  if stars > 0 and not chase.active then
    chase.active, chase.start, chase.top, chase.peak, chase.spikes, chase.blocks = true, now(), 0, 0, 0, 0
  elseif stars == 0 and chase.active then
    end_chase(true)
  end
  if not chase.active then return stars end
  chase.peak = math.max(chase.peak, stars)
  chase.top = math.max(chase.top, Nf.GET_ENTITY_SPEED(me()))
  if on.tougher and now() - last_upgrade > 2000 then last_upgrade = now() upgrade_cops(stars) end
  local driving = Nb.IS_PED_IN_ANY_VEHICLE(me(), false) and Nf.GET_ENTITY_SPEED(me()) > 8.0
  if on.spikes and stars >= 2 and driving and now() - last_spike > config.spike_every_ms then
    last_spike = now()
    local x, y, z, h = road_ahead(config.ahead_m)
    if x and lay_spikes(x, y, z, h) then chase.spikes = chase.spikes + 1
    else last_spike = now() - config.spike_every_ms + 1000 end  -- no road point yet: again in 1 s
  end
  if on.roadblocks and stars >= 3 and driving and now() - last_block > config.roadblock_every_ms then
    last_block = now()
    local x, y, z, h = road_ahead(config.ahead_m + 40.0)
    if x and build_roadblock(x, y, z, h) then chase.blocks = chase.blocks + 1
    else last_block = now() - config.roadblock_every_ms + 1000 end
  end
  if on.hud then
    local secs = (now() - chase.start) // 1000
    text(string.format("PURSUIT  %d:%02d   top %d km/h", secs // 60, secs % 60, math.floor(chase.top * 3.6)),
      0.5, 0.93, 0.42)
  end
  return stars
end

--- menu and loop ----------------------------------------------------------------------------------

local main = Menu.new("Pursuit", "POLICE CHASES")
setting(main, "Tougher police", "tougher", true)
setting(main, "Spike strips (2+ stars)", "spikes", true)
setting(main, "Roadblocks (3+ stars)", "roadblocks", true)
setting(main, "Surrender (hold L)", "surrender", true)
setting(main, "Chase HUD", "hud", true)
setting(main, "Summary when it ends", "summary", true)
main:Action("Wanted level +1", function()
  N.SET_PLAYER_WANTED_LEVEL(player(), math.min(5, wanted() + 1), false)
  N.SET_PLAYER_WANTED_LEVEL_NOW(player(), false)
end)
main:Action("Clear wanted level", function() N.CLEAR_PLAYER_WANTED_LEVEL(player()) end)
P.menu = main

local last_error = 0
function tick()
  local ok, err = pcall(function()
    local stars = update_chase()
    update_spikes()
    update_blocks(stars)
    update_surrender(stars)
  end)
  if not ok and now() - last_error > 5000 then last_error = now() log("update failed: " .. tostring(err)) end
  Menu.Update(config.menu_key, main)
end
