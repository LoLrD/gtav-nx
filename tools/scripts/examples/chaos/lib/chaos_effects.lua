-- chaos_effects.lua: effects ported from Chaos Mod V (https://github.com/gta-chaos-mod/ChaosModV, GPL-3.0),
-- natives only, for the Lua host on the Xbox 360 build. A derivative work, also under the GPL-3.0;
-- each effect keeps its source file and, where the original names one, its author (author = ...).
--
--   local E = require("chaos_effects")
--   E.start("peds_ragdoll")      -- -> "ok" | "fail" | "skip", message
--   E.update()                   -- every frame: ticks active effects, ends expired ones
--   E.stop_all()
--
-- Every effect is {id, name, file, duration, start, tick, stop}:
--   id/name are Chaos Mod's; file is the original source under ChaosMod/Effects/db/;
--   duration is seconds, "timed" (M.TIMED), "short" (M.SHORT) or 0 (one-shot); start/tick/stop get the effect table as `self`
--   (per-run state lives in self.s, reset before start). needs = {native names} are checked
--   before start; kills = true marks effects that can kill the player (the test runs them last).
--
-- The library is shared: require() returns the same table to every script, so chaos.lua and
-- chaos_test.lua see the same active list and the `test_active` flag.
--
-- Helper names follow Chaos Mod's Lua API (LuaScripts.cpp): GetAllPeds, GetAllVehicles,
-- CreatePoolPed, CreatePoolVehicle, CreatePoolProp, LoadModel, SetCompanionRelationship,
-- TeleportPlayer, GetRandomInt, GetRandomFloat, DisplayHelpText, GetEffectCompletionPercentage.

local S = require("shvdn")

local M = {}
M.TIMED = 20.0   -- seconds for timed effects
M.SHORT = 15.0   -- Chaos Mod's "short duration" timed effects
M.RADIUS = 110.0 -- how far "all peds / all vehicles" reaches around the player
M.POOL_MAX = 40  -- spawned entities kept before the oldest is released to the game
M.test_active = false

--- small helpers -------------------------------------------------------------------------------

local function me() return N.PLAYER_PED_ID() end
local function pl() return N.PLAYER_ID() end
local function coords(e) return Nv.GET_ENTITY_COORDS(e, true) end
local function in_veh(p) return Nb.IS_PED_IN_ANY_VEHICLE(p or me(), false) end
local function veh_of(p) return N.GET_VEHICLE_PED_IS_IN(p or me(), false) end
local function exists(e) return e ~= nil and e ~= 0 and Nb.DOES_ENTITY_EXIST(e) end
local function disable(c, group) N.DISABLE_CONTROL_ACTION(group or 0, c, true) end
local function u32(x) return x & 0xFFFFFFFF end
local function now() return N.GET_GAME_TIMER() end

function M.GetRandomInt(a, b) return math.random(a, b) end
function M.GetRandomFloat(a, b) return a + (b - a) * math.random() end
local rint, rfloat = M.GetRandomInt, M.GetRandomFloat

local has_cache = {}
local function has(name)
  local v = has_cache[name]
  if v == nil then v = native.exists(name); has_cache[name] = v end
  return v
end
M.has = has

-- Raise from an effect to report it as skipped (missing model, DLC content, ...), not failed.
function M.skip(reason) error({skip = reason}, 0) end

-- The first of several names this version of the game has, or nil.
local function first_native(...)
  for _, n in ipairs({...}) do if has(n) then return n end end
end

--- scheduler (instead of WAIT(5000) inside effects) ---------------------------------------------

local timers = {}
function M.after(ms, fn) timers[#timers + 1] = {at = game.time() + ms, fn = fn} end
local function run_timers()
  local t = game.time()
  for i = #timers, 1, -1 do
    if t >= timers[i].at then
      local tm = table.remove(timers, i)
      local ok, err = pcall(tm.fn)
      if not ok then log("chaos timer failed: " .. tostring(err)) end
    end
  end
end

--- "all" peds and vehicles ----------------------------------------------------------------------
-- No entity pools without memory access, so the world around the player is sampled with the
-- one-entity-at-a-time commands (GET_CLOSEST_PED / GET_CLOSEST_VEHICLE at random points,
-- GET_RANDOM_PED_AT_COORD, GET_RANDOM_VEHICLE_IN_SPHERE, vehicle occupants) into a cache.
-- update() keeps it fresh a few samples per frame; one-shot effects ask for a full refresh.

local world_peds, world_vehs = {}, {}
local VEH_FLAGS = {70, 0, 127, 23, 2, 4}

local function add_ped(h) if h and h ~= 0 then world_peds[h] = true end end
local function add_veh(h) if h and h ~= 0 then world_vehs[h] = true end end

local function add_occupants(v)
  local seats = N.GET_VEHICLE_MAX_NUMBER_OF_PASSENGERS(v)
  for seat = -1, math.min(seats, 8) - 1 do
    if not Nb.IS_VEHICLE_SEAT_FREE(v, seat) then add_ped(N.GET_PED_IN_VEHICLE_SEAT(v, seat)) end
  end
end

function M.sample_world(n, occupants)
  local p = me()
  if not exists(p) then return end
  local px, py, pz = coords(p)
  add_ped(p)
  if in_veh(p) then add_veh(veh_of(p)) end
  local R = M.RADIUS
  for i = 1, n do
    local a, d = math.random() * 2 * math.pi, math.sqrt(math.random()) * R
    local x, y = px + math.cos(a) * d, py + math.sin(a) * d
    local out = native.ref()
    if Nb.GET_CLOSEST_PED(x, y, pz, 30.0, true, true, out, false, false, -1) then add_ped(out:int()) end
    add_veh(N.GET_CLOSEST_VEHICLE(x, y, pz, 30.0, 0, VEH_FLAGS[i % #VEH_FLAGS + 1]))
  end
  add_ped(N.GET_RANDOM_PED_AT_COORD(px, py, pz, R, R, R, -1))
  add_veh(N.GET_RANDOM_VEHICLE_IN_SPHERE(px, py, pz, R, 0, 0))
  if occupants then
    for v in pairs(world_vehs) do if exists(v) then add_occupants(v) end end
  end
end

local function collect(set)
  local p = me()
  local px, py, pz = coords(p)
  local lim = (M.RADIUS * 1.5) ^ 2
  local list = {}
  for h in pairs(set) do
    if exists(h) then
      local x, y, z = coords(h)
      if (x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2 <= lim then list[#list + 1] = h else set[h] = nil end
    else
      set[h] = nil
    end
  end
  return list
end

-- Every ped near the player (the player included, as in Chaos Mod). fresh = sample now.
-- The host's world.peds()/world.vehicles() list every entity from the game's pools; sampling is
-- the fallback for hosts without them.
local function from_pool(list)
  local out = {}
  for _, h in ipairs(list) do out[#out + 1] = h end
  return out
end
function M.GetAllPeds(fresh)
  if world and world.peds then return from_pool(world.peds()) end
  if fresh then M.sample_world(48, true) end
  return collect(world_peds)
end
function M.GetAllVehicles(fresh)
  if world and world.vehicles then return from_pool(world.vehicles()) end
  if fresh then M.sample_world(48, false) end
  return collect(world_vehs)
end

--- spawning ------------------------------------------------------------------------------------

local pool = {}
local function pool_add(h)
  pool[#pool + 1] = h
  while #pool > M.POOL_MAX do
    local old = table.remove(pool, 1)
    if exists(old) then N.SET_ENTITY_AS_NO_LONGER_NEEDED(native.ref(old)) end
  end
  return h
end

function M.LoadModel(model, timeout)
  local h = type(model) == "string" and joaat(model) or model
  if not Nb.IS_MODEL_IN_CDIMAGE(h) then M.skip("model not in this game: " .. tostring(model)) end
  N.REQUEST_MODEL(h)
  local t0 = game.time()
  while not Nb.HAS_MODEL_LOADED(h) do
    if game.time() - t0 > (timeout or 5000) then error("model did not load: " .. tostring(model)) end
    wait(0)
  end
  return h
end

-- First model of the list that is in this version of the game (DLC models fall back).
local function pick_model(...)
  for _, m in ipairs({...}) do
    local h = type(m) == "string" and joaat(m) or m
    if Nb.IS_MODEL_IN_CDIMAGE(h) then return h end
  end
  M.skip("none of the models exist: " .. table.concat({...}, ", "))
end

local function pick_weapon(...)
  for _, w in ipairs({...}) do
    local h = joaat(w)
    if Nb.IS_WEAPON_VALID(h) then return h end
  end
  return 0
end

function M.CreatePoolPed(ped_type, model, x, y, z, heading)
  local h = M.LoadModel(model)
  local ped = N.CREATE_PED(ped_type, h, x + 0.0, y + 0.0, z + 0.0, (heading or 0) + 0.0, false, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  add_ped(ped)
  return pool_add(ped)
end

function M.CreatePoolPedInsideVehicle(veh, ped_type, model, seat)
  local h = M.LoadModel(model)
  local ped = N.CREATE_PED_INSIDE_VEHICLE(veh, ped_type, h, seat, false, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  add_ped(ped)
  return pool_add(ped)
end

function M.CreatePoolVehicle(model, x, y, z, heading)
  local h = M.LoadModel(model)
  local veh = N.CREATE_VEHICLE(h, x + 0.0, y + 0.0, z + 0.0, (heading or 0) + 0.0, false, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  add_veh(veh)
  return pool_add(veh)
end

-- A vehicle the game may clean up when it likes (Chaos Mod's CreateTempVehicle).
function M.CreateTempVehicle(model, x, y, z, heading)
  local h = M.LoadModel(model)
  local veh = N.CREATE_VEHICLE(h, x + 0.0, y + 0.0, z + 0.0, (heading or 0) + 0.0, false, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  add_veh(veh)
  N.SET_ENTITY_AS_NO_LONGER_NEEDED(native.ref(veh))
  return veh
end

function M.CreatePoolProp(model, x, y, z, dynamic)
  local h = M.LoadModel(model)
  local obj = N.CREATE_OBJECT(h, x + 0.0, y + 0.0, z + 0.0, false, false, dynamic and true or false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
  return pool_add(obj)
end

local function add_group(name)
  local r = native.ref()
  N.ADD_RELATIONSHIP_GROUP(name, r)
  return joaat(name)  -- a group's hash is the hash of its name, also when it already existed
end

-- Util/Peds.h CreateHostilePed
function M.CreateHostilePed(model, weapon)
  local p = me()
  local group = add_group("_HOSTILE_PED")
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, group, joaat("PLAYER"))
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, group, joaat("CIVMALE"))
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, group, joaat("CIVFEMALE"))
  local x, y, z = coords(p)
  local ped = M.CreatePoolPed(4, model, x, y, z, 0.0)
  if in_veh(p) then N.SET_PED_INTO_VEHICLE(ped, veh_of(p), -2) end
  N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, group)
  N.SET_PED_HEARING_RANGE(ped, 9999.0)
  -- (SET_PED_CONFIG_FLAG 281, "no writhe", is left out: the flag may be past the 2014 build's list.)
  N.SET_ENTITY_PROOFS(ped, false, true, true, false, false, false, false, false)
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 5, true)
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 46, true)
  N.SET_PED_CAN_RAGDOLL_FROM_PLAYER_IMPACT(ped, false)
  N.SET_RAGDOLL_BLOCKING_FLAGS(ped, 5)
  N.SET_PED_SUFFERS_CRITICAL_HITS(ped, false)
  if weapon and weapon ~= 0 then N.GIVE_WEAPON_TO_PED(ped, weapon, 9999, true, true) end
  N.TASK_COMBAT_PED(ped, p, 0, 16)
  N.SET_PED_FIRING_PATTERN(ped, 0xC6EE6B4C)
  return ped
end

-- Util/Peds.h SetCompanionRelationship
function M.SetCompanionRelationship(ped, name)
  local player_group = joaat("PLAYER")
  local group = add_group(name)
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(0, group, player_group)
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(0, player_group, group)
  N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, group)
end

-- Util/Vehicle.h SetSurroundingPedsInVehicles
function M.SetSurroundingPedsInVehicles(model, max_distance)
  local h = M.LoadModel(model)
  local p = me()
  local px, py, pz = coords(p)
  local count = 0
  for _, ped in ipairs(M.GetAllPeds(true)) do
    if not Nb.IS_PED_A_PLAYER(ped) and not Nb.IS_PED_DEAD_OR_DYING(ped, false) then
      local x, y, z = coords(ped)
      local dist = math.sqrt((x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2)
      local already = in_veh(ped) and N.GET_ENTITY_MODEL(veh_of(ped)) == h
      if (max_distance <= 0 or dist <= max_distance) and not already and count < 12 then
        local heading = Nf.GET_ENTITY_HEADING(ped)
        local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(ped)
        N.SET_ENTITY_COORDS(ped, x, y, z + 10.0, false, false, false, false)
        N.SET_PED_COMBAT_ATTRIBUTES(ped, 3, false)
        N.SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, true)
        local veh = M.CreateTempVehicle(h, x, y, z, heading)
        N.SET_PED_INTO_VEHICLE(ped, veh, -1)
        N.SET_VEHICLE_ENGINE_ON(veh, true, true)
        N.SET_ENTITY_VELOCITY(veh, vx, vy, vz)
        N.TASK_VEHICLE_MISSION_PED_TARGET(ped, veh, p, 13, 9999.0, 4176732, 0.0, 0.0, false)
        count = count + 1
      end
    end
  end
  N.SET_MODEL_AS_NO_LONGER_NEEDED(h)
end

-- Util/Player.h TeleportPlayer
function M.TeleportPlayer(x, y, z)
  local p = me()
  local e = in_veh(p) and veh_of(p) or p
  local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(e)
  local heading = Nf.GET_ENTITY_HEADING(e)
  N.SET_ENTITY_COORDS(e, x + 0.0, y + 0.0, z + 0.0, false, false, false, false)
  N.SET_ENTITY_HEADING(e, heading)
  N.SET_ENTITY_VELOCITY(e, vx, vy, vz)
end

function M.DisplayHelpText(text) S.UI.ShowHelpMessage(text, 1, false) end

-- Camera position + forward * dist (Util/Camera.h, the forward part).
local function cam_forward(dist)
  local cx, cy, cz = Nv.GET_GAMEPLAY_CAM_COORD()
  local rx, _, rz = Nv.GET_GAMEPLAY_CAM_ROT(2)
  local ax, az = math.rad(rx), math.rad(rz)
  local c = math.abs(math.cos(ax))
  return cx - math.sin(az) * c * dist, cy + math.cos(az) * c * dist, cz + math.sin(ax) * dist
end

local function load_ptfx(asset, timeout)
  N.REQUEST_NAMED_PTFX_ASSET(asset)
  local t0 = game.time()
  while not Nb.HAS_NAMED_PTFX_ASSET_LOADED(asset) do
    if game.time() - t0 > (timeout or 2000) then return false end
    wait(0)
  end
  return true
end
local function use_ptfx(asset)
  local n = first_native("USE_PARTICLE_FX_ASSET", "USE_PARTICLE_FX_ASSET_NEXT_CALL", "SET_PTFX_ASSET_NEXT_CALL")
  if not n then return false end
  native.call(n, asset)
  return true
end

local function load_weapon_asset(hash, timeout)
  N.REQUEST_WEAPON_ASSET(hash, 31, 0)
  local t0 = game.time()
  while not Nb.HAS_WEAPON_ASSET_LOADED(hash) do
    if game.time() - t0 > (timeout or 3000) then return false end
    wait(0)
  end
  return true
end

local function load_anim_dict(dict, timeout)
  N.REQUEST_ANIM_DICT(dict)
  local t0 = game.time()
  while not Nb.HAS_ANIM_DICT_LOADED(dict) do
    if game.time() - t0 > (timeout or 3000) then return false end
    wait(0)
  end
  return true
end

-- Screen/ScreenTimecycModifierController.cpp StartTransitionTimecycle
local function start_timecycle(name, strength)
  if N.GET_TIMECYCLE_TRANSITION_MODIFIER_INDEX() == -1 and N.GET_TIMECYCLE_MODIFIER_INDEX() == -1 then
    N.SET_TRANSITION_TIMECYCLE_MODIFIER(name, 5.0)
    N.SET_TIMECYCLE_MODIFIER_STRENGTH((strength or 1.0) + 0.0)
  end
end
local function stop_timecycle() N.CLEAR_TIMECYCLE_MODIFIER() end

local function vehicle_seats(veh)
  return N.GET_VEHICLE_MODEL_NUMBER_OF_SEATS(N.GET_ENTITY_MODEL(veh))
end

local TYRES = {0, 1, 2, 3, 4, 5, 45, 47}  -- the wheel ids the game uses

local function set_wanted(level)
  N.SET_PLAYER_WANTED_LEVEL(pl(), level, false)
  N.SET_PLAYER_WANTED_LEVEL_NOW(pl(), false)
end

--- the effects ---------------------------------------------------------------------------------

-- Timed effects use M.TIMED / M.SHORT at the time they start (so chaos.lua can change them).
local T, SH = "timed", "short"
local effects = {}
local function effect(e) effects[#effects + 1] = e end

-- Player -----------------------------------------------------------------------------------

effect{id = "player_ignite", name = "Ignite Player", file = "Player/PlayerIgnitePlayer.cpp", duration = 0, kills = true,
  start = function()
    local p = me()
    if in_veh(p) then
      local v = veh_of(p)
      N.SET_VEHICLE_ENGINE_HEALTH(v, -1.0)
      N.SET_VEHICLE_PETROL_TANK_HEALTH(v, -1.0)
      N.SET_VEHICLE_BODY_HEALTH(v, -1.0)
    else
      N.START_ENTITY_FIRE(p)
      M.after(5000, function() N.STOP_ENTITY_FIRE(p) end)
    end
  end}

effect{id = "player_upupaway", name = "Launch Player Up", file = "Player/PlayerLaunchUp.cpp", duration = 0,
  start = function()
    local p = me()
    if in_veh(p) then
      local v = veh_of(p)
      local vx, vy = Nv.GET_ENTITY_VELOCITY(v)
      N.SET_ENTITY_VELOCITY(v, vx, vy, 100.0)
    else
      local vx, vy = Nv.GET_ENTITY_VELOCITY(p)
      N.SET_PED_TO_RAGDOLL(p, 10000, 10000, 0, true, true, false)
      wait(0)
      N.SET_ENTITY_VELOCITY(p, vx, vy, 100.0)
    end
  end}

effect{id = "player_ragdoll", name = "Ragdoll", file = "Player/PlayerRagdoll.cpp", duration = 0,
  start = function()
    local p = me()
    N.CLEAR_PED_TASKS_IMMEDIATELY(p)
    N.SET_PED_TO_RAGDOLL(p, 10000, 10000, 0, true, true, false)
  end}

effect{id = "player_invincible", name = "Invincibility", file = "Player/PlayerInvincibility.cpp", duration = T,
  tick = function() N.SET_PLAYER_INVINCIBLE(pl(), true) end,
  stop = function() N.SET_PLAYER_INVINCIBLE(pl(), false) end}

effect{id = "player_heal", name = "HESOYAM", file = "Player/PlayerHesoyam.cpp", duration = 0,
  start = function()
    -- The original also adds $250k to the three SPx_TOTAL_CASH stats; left out (it changes the save).
    local p = me()
    N.SET_ENTITY_HEALTH(p, N.GET_PED_MAX_HEALTH(p))
    N.ADD_ARMOUR_TO_PED(p, 200)
    if in_veh(p) then N.SET_VEHICLE_FIXED(veh_of(p)) end
  end}

effect{id = "player_suicide", name = "Suicide", file = "Player/PlayerSuicide.cpp", duration = 0, kills = true,
  start = function()
    local p = me()
    if not in_veh(p) and Nb.IS_PED_ON_FOOT(p) and N.GET_PED_PARACHUTE_STATE(p) == -1
        and load_anim_dict("mp_suicide") then
      N.GIVE_WEAPON_TO_PED(p, joaat("WEAPON_PISTOL"), 9999, true, true)
      N.TASK_PLAY_ANIM(p, "mp_suicide", "pistol", 8.0, -1.0, 800, 1, 0.0, false, false, false)
      wait(750)
      N.SET_PED_SHOOTS_AT_COORD(p, 0.0, 0.0, 0.0, true)
      N.REMOVE_ANIM_DICT("mp_suicide")
    end
    N.SET_ENTITY_HEALTH(p, 0)
  end}

local DRUNK_CLIPSET = "move_m@drunk@verydrunk"
effect{id = "player_drunk", name = "Drunk", file = "Player/PlayerDrunk.cpp", duration = T,
  start = function(self) self.s.steer_in, self.s.steering, self.s.on = 0.0, 0.0, false end,
  tick = function(self)
    local s = self.s
    if not Nb.IS_GAMEPLAY_CAM_SHAKING() then N.SHAKE_GAMEPLAY_CAM("DRUNK_SHAKE", 2.0) end
    local p = me()
    N.SET_PED_IS_DRUNK(p, true)
    N.REQUEST_ANIM_SET(DRUNK_CLIPSET)
    if Nb.HAS_ANIM_SET_LOADED(DRUNK_CLIPSET) then N.SET_PED_MOVEMENT_CLIPSET(p, DRUNK_CLIPSET, 1.0) end
    N.SET_AUDIO_SPECIAL_EFFECT_MODE(2)
    if in_veh(p) then
      local v = veh_of(p)
      if N.GET_PED_IN_VEHICLE_SEAT(v, -1) ~= p then return end
      if s.on then N.SET_VEHICLE_STEER_BIAS(v, s.steering) end
      s.steer_in = s.steer_in - Nf.GET_FRAME_TIME()
      if s.steer_in < 0 then
        if s.on then
          s.steer_in = rfloat(0.0, 3.0)
        else
          s.steering = rfloat(-0.5, 0.5)
          s.steer_in = rfloat(0.0, 0.2)
        end
        s.on = not s.on
      end
    end
  end,
  stop = function()
    local p = me()
    N.SET_PED_IS_DRUNK(p, false)
    N.RESET_PED_MOVEMENT_CLIPSET(p, 0.0)
    N.REMOVE_CLIP_SET(DRUNK_CLIPSET)
    N.STOP_GAMEPLAY_CAM_SHAKING(true)
  end}

effect{id = "player_superrun", name = "Super Run & Super Jump", file = "Player/PlayerSuperRunJump.cpp", duration = T,
  tick = function()
    N.SET_RUN_SPRINT_MULTIPLIER_FOR_PLAYER(pl(), 1.49)
    N.SET_SUPER_JUMP_THIS_FRAME(pl())
  end,
  stop = function() N.SET_RUN_SPRINT_MULTIPLIER_FOR_PLAYER(pl(), 1.0) end}

effect{id = "player_keeprunning", name = "Help My W Key Is Stuck", file = "Player/PlayerKeepRunning.cpp", author = "Last0xygen, modified", duration = SH,
  tick = function()
    N.SIMULATE_PLAYER_INPUT_GAIT(pl(), 5.0, 100, 1.0, true, false)
    if has("SET_CONTROL_VALUE_NEXT_FRAME") then
      for _, c in ipairs({32, 71, 77, 87, 129, 136, 150, 232, 280}) do N.SET_CONTROL_VALUE_NEXT_FRAME(0, c, 1.0) end
    end
    for _, c in ipairs({72, 76, 88, 138, 139, 152, 153, 25, 44, 50, 68}) do disable(c) end
  end}

effect{id = "player_rapid_fire", name = "Rapid Fire", file = "Player/PlayerRapidFire.cpp", author = "Last0xygen", duration = T,
  tick = function()
    local p = me()
    local w = native.ref()
    if not Nb.GET_CURRENT_PED_WEAPON(p, w, true) then return end
    local weapon = w:int()
    if u32(N.GET_WEAPONTYPE_GROUP(weapon)) == 0xD49321D4 then return end            -- unarmed
    if u32(weapon) == 0x42BF8A85 or u32(weapon) == 0xB62D1F67 then return end       -- minigun, hellbringer
    disable(24) disable(68) disable(69) disable(257, 2)
    local firing
    if in_veh(p) then
      firing = Nb.IS_DISABLED_CONTROL_PRESSED(0, 68) and Nb.IS_DISABLED_CONTROL_PRESSED(0, 69)
    else
      firing = Nb.IS_DISABLED_CONTROL_PRESSED(0, 24) or Nb.IS_DISABLED_CONTROL_PRESSED(2, 257)
    end
    if firing then
      local lx, ly, lz = cam_forward(0.0)
      local tx, ty, tz = cam_forward(10.0)
      for _ = 1, 2 do
        N.SHOOT_SINGLE_BULLET_BETWEEN_COORDS(lx, ly, lz, tx, ty, tz, 5, true, weapon, p, true, false, 24000.0)
      end
    end
  end}

effect{id = "player_poof", name = "Deadly Aim", file = "Player/PlayerPoof.cpp", author = "Slothersbee, modified", duration = T,
  tick = function()
    N.STOP_GAMEPLAY_CAM_SHAKING(true)
    local target = native.ref()
    if Nb.GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(pl(), target) then
      local t = target:int()
      if (Nb.IS_ENTITY_A_PED(t) or Nb.IS_ENTITY_A_VEHICLE(t)) and not Nb.IS_ENTITY_DEAD(t) then
        local x, y, z = coords(t)
        N.SET_ENTITY_HEALTH(t, 0)
        N.SET_ENTITY_INVINCIBLE(t, false)
        N.ADD_EXPLOSION(x, y, z, 9, 100.0, true, false, 3.0)
      end
    end
  end}

effect{id = "player_tpclosestveh", name = "Set Player Into Closest Vehicle", file = "Player/PlayerSetIntoClosestVeh.cpp",
  duration = 0,
  start = function()
    local p = me()
    local own = in_veh(p) and veh_of(p) or 0
    local px, py, pz = coords(p)
    local closest, best = 0, 9999.0
    for _, v in ipairs(M.GetAllVehicles(true)) do
      if v ~= own and Nb.IS_VEHICLE_DRIVEABLE(v, false) then
        local x, y, z = coords(v)
        local d = math.sqrt((x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2)
        if d < best then closest, best = v, d end
      end
    end
    if closest == 0 then return end
    local peds = {p}
    if own ~= 0 then
      for seat = -1, vehicle_seats(own) - 2 do
        if not Nb.IS_VEHICLE_SEAT_FREE(own, seat) then
          local sp = N.GET_PED_IN_VEHICLE_SEAT(own, seat)
          if sp ~= p then peds[#peds + 1] = sp end
        end
      end
    end
    local max_seats = vehicle_seats(closest)
    for i, ped in ipairs(peds) do
      if i > max_seats then break end
      local seat = i - 2
      if not Nb.IS_VEHICLE_SEAT_FREE(closest, seat) then
        N.CLEAR_PED_TASKS_IMMEDIATELY(N.GET_PED_IN_VEHICLE_SEAT(closest, seat))
        wait(0)
      end
      N.SET_PED_INTO_VEHICLE(ped, closest, seat)
    end
  end}

effect{id = "player_randclothes", name = "Randomize Player Clothes", file = "Player/PlayerRandomClothes.cpp", duration = 0,
  start = function()
    local p = me()
    for i = 0, 11 do
      local n = N.GET_NUMBER_OF_PED_DRAWABLE_VARIATIONS(p, i)
      local drawable = n <= 0 and 0 or rint(0, n - 1)
      local nt = N.GET_NUMBER_OF_PED_TEXTURE_VARIATIONS(p, i, drawable)
      local texture = nt <= 0 and 0 or rint(0, nt - 1)
      N.SET_PED_COMPONENT_VARIATION(p, i, drawable, texture, rint(0, 3))
      if i < 4 then
        local pn = N.GET_NUMBER_OF_PED_PROP_DRAWABLE_VARIATIONS(p, i)
        local prop = pn <= 0 and 0 or rint(0, pn - 1)
        local pt = N.GET_NUMBER_OF_PED_PROP_TEXTURE_VARIATIONS(p, i, drawable)
        local ptex = pt <= 0 and 0 or rint(0, pt - 1)
        N.SET_PED_PROP_INDEX(p, i, prop, ptex, true)
      end
    end
  end}

effect{id = "player_heavyrecoil", name = "Heavy Recoil", file = "Player/PlayerHeavyRecoil.cpp", author = "Last0xygen", duration = T,
  start = function(self) self.s.frames, self.s.h = 0, 0.0 end,
  tick = function(self)
    -- The original WAITs 10 frames inside the tick; here the kick is spread over the next ticks.
    local s = self.s
    if s.frames == 0 and Nb.IS_PED_SHOOTING(me()) then
      local w = native.ref()
      if Nb.GET_CURRENT_PED_WEAPON(me(), w, true) and N.GET_WEAPON_DAMAGE_TYPE(w:int()) == 3 then
        s.frames, s.h = 10, rfloat(-100.0, 100.0) / 10.0
      end
    end
    if s.frames > 0 then
      N.SET_GAMEPLAY_CAM_RELATIVE_PITCH(Nf.GET_GAMEPLAY_CAM_RELATIVE_PITCH() + 0.1, 1.0)
      N.SET_GAMEPLAY_CAM_RELATIVE_HEADING(Nf.GET_GAMEPLAY_CAM_RELATIVE_HEADING() + s.h / 10.0)
      s.frames = s.frames - 1
    end
  end}

effect{id = "player_lockcamera", name = "Lock Camera", file = "Player/PlayerLockCamera.cpp", author = "dzwdz, modified", duration = T,
  tick = function()
    -- _SET_GAMEPLAY_CAM_RELATIVE_ROTATION(0, 0, 0) is a later command; heading/pitch do the same.
    N.SET_GAMEPLAY_CAM_RELATIVE_HEADING(0.0)
    N.SET_GAMEPLAY_CAM_RELATIVE_PITCH(0.0, 1.0)
    if not in_veh() then disable(2) end
    if not Nb.IS_PLAYER_FREE_AIMING(pl()) then disable(1) end
  end}

effect{id = "player_movementx5", name = "5x Movement Speed", file = "Player/PlayerMovementSpeed.cpp", duration = T,
  tick = function() N.SET_PED_MOVE_RATE_OVERRIDE(me(), 5.0) end}

effect{id = "player_movementx05", name = "0.5x Movement Speed", file = "Player/PlayerMovementSpeed.cpp", duration = SH,
  tick = function() N.SET_PED_MOVE_RATE_OVERRIDE(me(), 0.5) end}

effect{id = "player_nosprint", name = "No Sprint & No Jump", file = "Player/PlayerNoSprintJump.cpp", duration = T,
  tick = function() disable(21) disable(22) end}

effect{id = "player_nospecial", name = "No Special Ability", file = "Player/PlayerNoSpecial.cpp", duration = T,
  tick = function() N.SPECIAL_ABILITY_DEPLETE_METER(pl(), true) end}

effect{id = "player_5stars", name = "5 Wanted Stars", file = "Player/PlayerWantedController.cpp", duration = 0,
  start = function() set_wanted(5) end}

effect{id = "player_plus2stars", name = "+2 Wanted Stars", file = "Player/PlayerWantedController.cpp", duration = 0,
  start = function() set_wanted(math.min(5, N.GET_PLAYER_WANTED_LEVEL(pl()) + 2)) end}

effect{id = "player_neverwanted", name = "Never Wanted", file = "Player/PlayerWantedController.cpp", duration = T,
  tick = function()
    N.SET_PLAYER_WANTED_LEVEL(pl(), 0, false)
    N.SET_PLAYER_WANTED_LEVEL_NOW(pl(), true)
  end}

effect{id = "player_pacifist", name = "Pacifist", file = "Player/PlayerPacifist.cpp", author = "ProfessorBiddle, requested thousands of times on discord", duration = T, kills = true,
  start = function(self) self.s.last = -1 end,
  tick = function(self)
    local total = 0
    for _, stat in ipairs({"SP0_KILLS", "SP1_KILLS", "SP2_KILLS"}) do
      local r = native.ref()
      N.STAT_GET_INT(joaat(stat), r, -1)
      total = total + r:int()
    end
    if self.s.last >= 0 and total > self.s.last then
      N.START_ENTITY_FIRE(me())
      N.SET_ENTITY_HEALTH(me(), 0)
    end
    self.s.last = total
  end}

-- Peds -------------------------------------------------------------------------------------

effect{id = "peds_ignite", name = "Ignite All Nearby Peds", file = "Peds/PedsIgniteNearby.cpp", duration = 0,
  start = function()
    for _, ped in ipairs(M.GetAllPeds(true)) do
      if not Nb.IS_PED_A_PLAYER(ped) then N.START_ENTITY_FIRE(ped) end
    end
  end}

effect{id = "peds_launchnearby", name = "Launch All Nearby Peds Up", file = "Peds/PedsLaunchNearbyPeds.cpp", duration = 0,
  start = function()
    local launched = {}
    for _, ped in ipairs(M.GetAllPeds(true)) do
      if not Nb.IS_PED_A_PLAYER(ped) then
        local vx, vy = Nv.GET_ENTITY_VELOCITY(ped)
        N.CLEAR_PED_TASKS_IMMEDIATELY(ped)
        N.SET_PED_TO_RAGDOLL(ped, 10000, 10000, 0, true, true, false)
        launched[#launched + 1] = {ped, vx, vy}
      end
    end
    wait(0)
    for _, l in ipairs(launched) do
      if exists(l[1]) then N.SET_ENTITY_VELOCITY(l[1], l[2], l[3], 100.0) end
    end
  end}

effect{id = "peds_ragdoll", name = "Ragdoll Everyone", file = "Peds/PedsRagdoll.cpp", author = "Lucas7yoshi, modified", duration = 0,
  start = function()
    for _, ped in ipairs(M.GetAllPeds(true)) do
      N.CLEAR_PED_TASKS_IMMEDIATELY(ped)
      N.SET_PED_TO_RAGDOLL(ped, 10000, 10000, 0, true, true, false)
    end
  end}

effect{id = "peds_flee", name = "All Nearby Peds Are Fleeing", file = "Peds/PedsNearbyFlee.cpp", duration = 0,
  start = function()
    local p = me()
    for _, ped in ipairs(M.GetAllPeds(true)) do
      if not Nb.IS_PED_A_PLAYER(ped) then
        N.TASK_REACT_AND_FLEE_PED(ped, p)
        N.SET_PED_FLEE_ATTRIBUTES(ped, 2, true)
      end
    end
  end}

effect{id = "peds_attackplayer", name = "All Peds Attack Player", file = "Peds/PedsAttackPlayer.cpp", duration = T,
  start = function(self) self.s.group = add_group("_ATTACK_PLAYER"); self.s.done = {} end,
  tick = function(self)
    local enemy, player_group = self.s.group, joaat("PLAYER")
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, enemy, player_group)
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, player_group, enemy)
    local p, group = me(), N.GET_PLAYER_GROUP(pl())
    for _, ped in ipairs(M.GetAllPeds()) do
      -- The original re-tasks every ped every frame; once per ped keeps them from stuttering here.
      if not Nb.IS_PED_A_PLAYER(ped) and not self.s.done[ped] then
        if Nb.IS_PED_IN_GROUP(ped) and N.GET_PED_GROUP_INDEX(ped) == group then N.REMOVE_PED_FROM_GROUP(ped) end
        N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, enemy)
        N.SET_PED_COMBAT_ATTRIBUTES(ped, 5, true)
        N.SET_PED_COMBAT_ATTRIBUTES(ped, 46, true)
        N.SET_PED_FLEE_ATTRIBUTES(ped, 2, true)
        N.TASK_COMBAT_PED(ped, p, 0, 16)
        self.s.done[ped] = true
      end
    end
  end}

effect{id = "playerveh_exit", name = "Everyone Exits Their Vehicles", file = "Peds/PedsExitVeh.cpp", duration = 0,
  start = function()
    for _, ped in ipairs(M.GetAllPeds(true)) do
      if in_veh(ped) then N.TASK_LEAVE_VEHICLE(ped, veh_of(ped), 4160) end
    end
  end}

effect{id = "peds_hands_up", name = "Hands Up!", file = "Peds/PedsHandsUp.cpp", author = "Juhana", duration = 0,
  start = function()
    for _, ped in ipairs(M.GetAllPeds(true)) do
      local t = N.GET_PED_TYPE(ped)
      if t ~= 6 and t ~= 27 and not Nb.IS_PED_DEAD_OR_DYING(ped, true) then
        N.TASK_HANDS_UP(ped, 5000, 0, -1, true)
        N.SET_PED_DROPS_WEAPON(ped)
      end
    end
  end}

effect{id = "spawn_angry_chimp", name = "Spawn Angry Chimp", file = "Peds/PedsSpawnAngryChimp.cpp", author = "Marvis", duration = 0,
  start = function()
    -- WEAPON_STONE_HATCHET is a later DLC weapon: fall back to the hatchet, then the knife.
    M.CreateHostilePed(pick_model(2825402133, "a_c_chimp"),
      pick_weapon("WEAPON_STONE_HATCHET", "WEAPON_HATCHET", "WEAPON_KNIFE"))
  end}

effect{id = "peds_spawn_juggernaut", name = "Spawn Juggernaut", file = "Peds/PedsSpawnJuggernaut.cpp", author = "Last0xygen", duration = 0,
  start = function()
    local ped = M.CreateHostilePed(pick_model("u_m_y_juggernaut_01"), pick_weapon("WEAPON_MINIGUN"))
    N.SET_PED_ARMOUR(ped, 250)
    N.SET_PED_ACCURACY(ped, 3)
  end}

effect{id = "peds_spawnfancats", name = "Spawn Fan Cats", file = "Peds/PedsSpawnFanCats.cpp", duration = 0,
  start = function()
    local model = pick_model("a_c_cat_01")
    local group = add_group("_FAN_CATS")
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(0, group, joaat("PLAYER"))
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(0, joaat("PLAYER"), group)
    local x, y, z = coords(me())
    for _ = 1, 3 do
      local ped = M.CreatePoolPed(28, model, x, y, z, 0.0)
      N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, group)
      N.SET_PED_AS_GROUP_MEMBER(ped, N.GET_PLAYER_GROUP(pl()))
    end
  end}

effect{id = "spawn_chop", name = "Spawn Companion Doggo", file = "Peds/PedsSpawnCompanionChop.cpp", duration = 0,
  start = function()
    local p = me()
    local x, y, z = coords(p)
    local ped = M.CreatePoolPed(28, pick_model("a_c_chop"), x, y, z, Nf.GET_ENTITY_HEADING(p))
    N.SET_PED_COMBAT_ATTRIBUTES(ped, 0, false)
    M.SetCompanionRelationship(ped, "_COMPANION_CHOP")
    N.SET_PED_HEARING_RANGE(ped, 9999.0)
    N.SET_PED_AS_GROUP_MEMBER(ped, N.GET_PLAYER_GROUP(pl()))
  end}

effect{id = "peds_spawnballasquad", name = "Spawn Balla Squad", file = "Peds/PedsSpawnBallaSquad.cpp", author = "Last0xygen", duration = 0,
  start = function()
    local ballas = {-198252413, 588969535, 361513884, -1492432238, -1410400252, 599294057}
    local group = add_group("_ENEMY_BALLAS")
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, group, joaat("PLAYER"))
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, joaat("PLAYER"), group)
    local p = me()
    local x, y, z = coords(p)
    local heading = Nf.GET_ENTITY_HEADING(in_veh(p) and veh_of(p) or p)
    -- Virgo2 is a later DLC car: fall back to cars the base game has.
    local veh = M.CreatePoolVehicle(pick_model("virgo2", "virgo", "buccaneer", "emperor"), x, y, z, heading)
    N.SET_VEHICLE_COLOURS(veh, 148, 148)
    N.SET_VEHICLE_ENGINE_ON(veh, true, true)
    wait(0)
    local smg = pick_weapon("WEAPON_MICROSMG")
    for i = 1, 2 do
      local model = ballas[rint(1, #ballas)]
      if not Nb.IS_MODEL_IN_CDIMAGE(model) then model = pick_model("g_m_y_ballaorig_01", "g_m_y_ballasout_01") end
      local ped = M.CreatePoolPed(4, model, x, y, z, Nf.GET_ENTITY_HEADING(p))
      N.SET_PED_INTO_VEHICLE(ped, veh, i == 1 and -1 or -2)
      N.SET_PED_COMBAT_ATTRIBUTES(ped, 3, false)
      N.SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, true)
      N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, group)
      N.SET_PED_HEARING_RANGE(ped, 9999.0)
      N.GIVE_WEAPON_TO_PED(ped, smg, 9999, true, true)
      N.SET_PED_ACCURACY(ped, 50)
      N.TASK_COMBAT_PED(ped, p, 0, 16)
    end
  end}

effect{id = "peds_ghost", name = "Everyone Is A Ghost", file = "Peds/PedsInvisiblePeds.cpp", duration = T,
  tick = function() for _, ped in ipairs(M.GetAllPeds()) do N.SET_ENTITY_ALPHA(ped, 0, false) end end,
  stop = function() for _, ped in ipairs(M.GetAllPeds()) do N.RESET_ENTITY_ALPHA(ped) end end}

effect{id = "peds_remweps", name = "Remove Weapons From Everyone", file = "Peds/PedsStripWeapons.cpp", duration = 0,
  start = function() for _, ped in ipairs(M.GetAllPeds(true)) do N.REMOVE_ALL_PED_WEAPONS(ped, false) end end}

effect{id = "peds_explosive", name = "Explosive Peds", file = "Peds/PedsExplosive.cpp", duration = T,
  tick = function()
    for _, ped in ipairs(M.GetAllPeds()) do
      if not Nb.IS_PED_A_PLAYER(ped) and N.GET_ENTITY_MAX_HEALTH(ped) > 0
          and (Nb.IS_PED_INJURED(ped) or Nb.IS_PED_RAGDOLL(ped)) then
        local x, y, z = coords(ped)
        N.ADD_EXPLOSION(x, y, z, 4, 9999.0, true, false, 1.0)
        N.SET_ENTITY_HEALTH(ped, 0)
        N.SET_ENTITY_MAX_HEALTH(ped, 0)
      end
    end
  end}

effect{id = "peds_cops", name = "All Peds Are Cops", file = "Peds/PedsCops.cpp", duration = T,
  tick = function()
    for _, ped in ipairs(M.GetAllPeds()) do
      local t = N.GET_PED_TYPE(ped)
      if not Nb.IS_PED_A_PLAYER(ped) and t ~= 0 and t ~= 1 and t ~= 2 then N.SET_PED_AS_COP(ped, true) end
    end
  end}

effect{id = "peds_slidy", name = "Slidy Peds", file = "Peds/PedsJumpy.cpp", duration = T,
  tick = function()
    for _, ped in ipairs(M.GetAllPeds()) do
      if not in_veh(ped) and not Nb.IS_PED_A_PLAYER(ped) and not Nb.IS_ENTITY_A_MISSION_ENTITY(ped) then
        N.TASK_JUMP(ped, false, false, false)
      end
    end
  end}

effect{id = "peds_obliterate", name = "Obliterate All Nearby Peds", file = "Peds/PedsObliterateNearby.cpp", duration = 0,
  start = function()
    -- The orbital cannon particles/sound (scr_xm_orbital) are a 2017 DLC: explosions only.
    local count = 5
    for _, ped in ipairs(M.GetAllPeds(true)) do
      if not Nb.IS_PED_A_PLAYER(ped) then
        local x, y, z = coords(ped)
        N.ADD_EXPLOSION(x, y, z, 9, 100.0, true, false, 3.0)
        N.SET_ENTITY_HEALTH(ped, 0)
        count = count - 1
        if count == 0 then count = 5; wait(0) end
      end
    end
  end}

effect{id = "peds_flip", name = "Spinning Peds", file = "Peds/PedsFlipAll.cpp", author = "ProfessorBiddle", duration = SH,
  tick = function()
    local p = me()
    for _, ped in ipairs(M.GetAllPeds()) do
      if ped ~= p and not in_veh(ped) then
        local rx, ry, rz = Nv.GET_ENTITY_ROTATION(ped, 2)
        N.SET_ENTITY_ROTATION(ped, rx + 40.0, ry + 40.0, rz, 2, true)
      end
    end
  end}

effect{id = "peds_busbois", name = "Bus Bois", file = "Peds/PedsBusBois.cpp", author = "ProfessorBiddle", duration = 0,
  start = function() M.SetSurroundingPedsInVehicles(pick_model("bus"), 120.0) end}

effect{id = "peds_tank_bois", name = "Tanks A Lot", file = "Peds/PedsTankBois.cpp", author = "Last0xygen", duration = 0,
  start = function() M.SetSurroundingPedsInVehicles(pick_model("rhino"), 120.0) end}

effect{id = "peds_mowermates", name = "Mower Mates", file = "Peds/PedsMowerMates.cpp", author = "Lunascape, modified from Bus Bois, modified by Last0xygen", duration = 0,
  start = function() M.SetSurroundingPedsInVehicles(pick_model("mower"), 120.0) end}

effect{id = "peds_scooterbrothers", name = "Scooter Brothers", file = "Peds/PedsScooterBrothers.cpp", duration = 0,
  start = function() M.SetSurroundingPedsInVehicles(pick_model("faggio", "faggio2"), -1) end}

effect{id = "peds_invincible", name = "Everyone Is Invincible", file = "Peds/PedsInvinciblePeds.cpp", duration = T,
  tick = function() for _, ped in ipairs(M.GetAllPeds()) do N.SET_ENTITY_INVINCIBLE(ped, true) end end,
  stop = function() for _, ped in ipairs(M.GetAllPeds()) do N.SET_ENTITY_INVINCIBLE(ped, false) end end}

effect{id = "peds_eternal_screams", name = "Eternal Screams", file = "Peds/PedsEternalScreams.cpp", author = "Joshuax8", duration = SH,
  tick = function() for _, ped in ipairs(M.GetAllPeds()) do N.PLAY_PAIN(ped, 8, 0.0, 0) end end}

effect{id = "player_noragdoll", name = "No Ragdoll", file = "Peds/PedsNoRagdoll.cpp", duration = T,
  tick = function() for _, ped in ipairs(M.GetAllPeds()) do N.SET_PED_CAN_RAGDOLL(ped, false) end end,
  stop = function() for _, ped in ipairs(M.GetAllPeds()) do N.SET_PED_CAN_RAGDOLL(ped, true) end end}

-- Vehicles ---------------------------------------------------------------------------------

effect{id = "vehs_upupaway", name = "Launch All Vehicles Up", file = "Vehs/VehsAllVehsLaunchUp.cpp", duration = 0,
  start = function()
    for _, v in ipairs(M.GetAllVehicles(true)) do
      local vx, vy = Nv.GET_ENTITY_VELOCITY(v)
      N.SET_ENTITY_VELOCITY(v, vx, vy, 100.0)
    end
  end}

effect{id = "playerveh_poptires", name = "Pop Tires Of Every Vehicle", file = "Vehs/VehsPopTires.cpp", duration = 0,
  start = function()
    for _, v in ipairs(M.GetAllVehicles(true)) do
      N.SET_VEHICLE_TYRES_CAN_BURST(v, true)
      for _, t in ipairs(TYRES) do N.SET_VEHICLE_TYRE_BURST(v, t, true, 1000.0) end
    end
  end}

effect{id = "vehs_explode", name = "Explode All Nearby Vehicles", file = "Vehs/VehsExplodeNearby.cpp", duration = 0,
  start = function()
    local own = in_veh() and veh_of() or 0
    local count = 3
    for _, v in ipairs(M.GetAllVehicles(true)) do
      if v ~= own then
        N.EXPLODE_VEHICLE(v, true, false)
        count = count - 1
        if count == 0 then count = 3; wait(0) end
      end
    end
  end}

effect{id = "playerveh_killengine", name = "Kill Engine Of Every Vehicle", file = "Vehs/VehsKillEngine.cpp", duration = 0,
  start = function() for _, v in ipairs(M.GetAllVehicles(true)) do N.SET_VEHICLE_ENGINE_HEALTH(v, 0.0) end end}

effect{id = "vehs_lockdoors", name = "Lock All Vehicles", file = "Vehs/VehsLockAll.cpp", duration = 0,
  start = function() for _, v in ipairs(M.GetAllVehicles(true)) do N.SET_VEHICLE_DOORS_LOCKED(v, 2) end end}

effect{id = "vehs_nogravity", name = "Vehicles Have No Gravity", file = "Vehs/VehsNoGrav.cpp", duration = SH,
  tick = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_VEHICLE_GRAVITY(v, false) end end,
  stop = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_VEHICLE_GRAVITY(v, true) end end}

effect{id = "vehs_ghost", name = "Invisible Vehicles", file = "Vehs/VehsInvisible.cpp", duration = T,
  tick = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_ENTITY_ALPHA(v, 0, false) end end,
  stop = function() for _, v in ipairs(M.GetAllVehicles()) do N.RESET_ENTITY_ALPHA(v) end end}

effect{id = "vehs_honkconstant", name = "All Vehicles Honk", file = "Vehs/VehsAllHorn.cpp", duration = T,
  tick = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_HORN_PERMANENTLY_ON(v) end end}

effect{id = "playerveh_repair", name = "Repair All Vehicles", file = "Vehs/VehsRepairAll.cpp", duration = 0,
  start = function()
    local count = 5
    for _, v in ipairs(M.GetAllVehicles(true)) do
      N.SET_VEHICLE_FIXED(v)
      N.SET_VEHICLE_DIRT_LEVEL(v, 0.0)
      N.SET_VEHICLE_ENGINE_HEALTH(v, 1000.0)
      N.SET_VEHICLE_PETROL_TANK_HEALTH(v, 1000.0)
      N.SET_VEHICLE_BODY_HEALTH(v, 1000.0)
      N.SET_VEHICLE_UNDRIVEABLE(v, false)
      N.SET_VEHICLE_ON_GROUND_PROPERLY(v)
      count = count - 1
      if count == 0 then count = 5; wait(0) end
    end
  end}

effect{id = "playerveh_breakdoors", name = "Break Doors Of Every Vehicle", file = "Vehs/VehsBreakDoors.cpp", duration = 0,
  start = function()
    local count = 10
    for _, v in ipairs(M.GetAllVehicles(true)) do
      for i = 0, 5 do
        if exists(v) then N.SET_VEHICLE_DOOR_BROKEN(v, i, false) end
        count = count - 1
        if count == 0 then count = 10; wait(0) end
      end
    end
  end}

effect{id = "vehs_crumble", name = "Crumbling Vehicles", file = "Vehs/VehsCrumble.cpp", author = "Juhana", duration = SH,
  tick = function()
    local vehs = M.GetAllVehicles()
    if #vehs > 0 then
      local v = vehs[rint(1, #vehs)]
      -- (SET_VEHICLE_DAMAGE, as the original uses, crashes the 360 build: guest read of 0xE4.)
      N.SET_VEHICLE_BODY_HEALTH(v, math.max(0.0, Nf.GET_VEHICLE_BODY_HEALTH(v) - rfloat(20.0, 80.0)))
      N.SET_VEHICLE_ENGINE_HEALTH(v, math.max(100.0, Nf.GET_VEHICLE_ENGINE_HEALTH(v) - rfloat(10.0, 40.0)))
      N.SMASH_VEHICLE_WINDOW(v, rint(0, 7))
      if math.random() < 0.15 then N.SET_VEHICLE_TYRE_BURST(v, rint(0, 5), false, 1000.0) end
    end
  end}

effect{id = "playerveh_explode", name = "Detonate Current Vehicle", file = "Vehs/VehsPlayerVehExplode.cpp",
  duration = 6.0, kills = true,
  -- The original loops with WAIT(0) in OnStart for 5 s; here that loop is the tick of a 6 s effect.
  start = function(self)
    local s = self.s
    s.veh = in_veh() and veh_of() or 0
    s.timer, s.beep, s.last = 5000.0, 5000.0, now()
    s.seats = s.veh ~= 0 and vehicle_seats(s.veh) or 0
  end,
  tick = function(self)
    local s = self.s
    if s.veh == 0 or s.done or not exists(s.veh) then return end
    local t = now()
    s.timer = s.timer - (t - s.last)
    s.last = t
    if s.timer < s.beep then
      s.beep = s.beep * 0.8
      -- The original's Beep_Red / DLC_HEIST_HACKING_SNAKE_SOUNDS is a heists DLC sound.
      N.PLAY_SOUND_FROM_ENTITY(-1, "NAV_UP_DOWN", s.veh, "HUD_FRONTEND_DEFAULT_SOUNDSET", false, 0)
    end
    if not Nb.IS_PED_IN_VEHICLE(me(), s.veh, false) then
      for seat = -1, s.seats - 2 do
        local ped = N.GET_PED_IN_VEHICLE_SEAT(s.veh, seat)
        if ped ~= 0 then N.TASK_LEAVE_VEHICLE(ped, s.veh, 4160) end
      end
    end
    if s.timer <= 0 then
      N.EXPLODE_VEHICLE(s.veh, true, false)
      s.done = true
    end
  end}

effect{id = "vehs_slippery", name = "Slippery Vehicles", file = "Vehs/VehsSlipperyVehs.cpp", duration = T,
  start = function(self) self.s.toggle = true end,
  tick = function(self)
    for _, v in ipairs(M.GetAllVehicles()) do
      N.SET_VEHICLE_REDUCE_GRIP(v, self.s.toggle)
      self.s.toggle = not self.s.toggle
    end
  end,
  stop = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_VEHICLE_REDUCE_GRIP(v, false) end end}

effect{id = "vehs_alarmloop", name = "Alarmy Vehicles", file = "Vehs/VehsTriggerAlarm.cpp", duration = T,
  start = function(self) self.s.last = 0 end,
  tick = function(self)
    local t = now()
    if self.s.last < t - 2000 then
      self.s.last = t
      for _, v in ipairs(M.GetAllVehicles()) do
        N.SET_VEHICLE_ALARM(v, true)
        N.START_VEHICLE_ALARM(v)
      end
    end
  end,
  stop = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_VEHICLE_ALARM(v, false) end end}

effect{id = "veh_30mphlimit", name = "30MPH Speed Limit", file = "Vehs/Vehs30mphLimit.cpp", author = "Lucas7yoshi", duration = SH,
  needs = {"SET_ENTITY_MAX_SPEED"},  -- the original's _SET_VEHICLE_MAX_SPEED
  tick = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_ENTITY_MAX_SPEED(v, 13.41) end end,
  stop = function()
    for _, v in ipairs(M.GetAllVehicles()) do
      N.SET_ENTITY_MAX_SPEED(v, Nf.GET_VEHICLE_MODEL_ESTIMATED_MAX_SPEED(N.GET_ENTITY_MODEL(v)))
    end
  end}

effect{id = "notraffic", name = "No Traffic", file = "Vehs/VehsNoTraffic.cpp", duration = T,
  tick = function()
    N.SET_AMBIENT_VEHICLE_RANGE_MULTIPLIER_THIS_FRAME(0.0)
    N.SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
    N.SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
    N.SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
  end}

local DOOR_CAN_BREAK = "SET_DOOR_ALLOWED_TO_BE_BROKEN_OFF"  -- the original's _SET_VEHICLE_DOOR_CAN_BREAK
effect{id = "vehs_spamdoors", name = "Spammy Vehicle Doors", file = "Vehs/VehsSpamDoors.cpp", author = "Lucas7yoshi", duration = T,
  start = function(self) self.s.last = now() end,
  tick = function(self)
    local t = now()
    if self.s.last < t - 500 then
      for _, v in ipairs(M.GetAllVehicles()) do
        for i = 0, 6 do
          N.SET_VEHICLE_DOOR_OPEN(v, i, false, false)
          if has(DOOR_CAN_BREAK) then native.call(DOOR_CAN_BREAK, v, i, false) end
        end
      end
    end
    if self.s.last < t - 1000 then
      self.s.last = t
      for _, v in ipairs(M.GetAllVehicles()) do N.SET_VEHICLE_DOORS_SHUT(v, false) end
    end
  end,
  stop = function()
    if not has(DOOR_CAN_BREAK) then return end
    for _, v in ipairs(M.GetAllVehicles()) do
      for i = 0, 6 do native.call(DOOR_CAN_BREAK, v, i, true) end
    end
  end}

effect{id = "vehs_rotall", name = "Flip All Vehicles", file = "Vehs/VehsRotAll.cpp", duration = 0,
  start = function()
    for _, v in ipairs(M.GetAllVehicles(true)) do
      local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(v)
      local rx, ry, rz = Nv.GET_ENTITY_ROTATION(v, 2)
      if rint(0, 1) == 1 then
        rx = rx < 180.0 and rx + 180.0 or rx - 180.0
      else
        ry = ry < 180.0 and ry + 180.0 or ry - 180.0
      end
      N.SET_ENTITY_ROTATION(v, rx, ry, rz, 2, true)
      N.SET_ENTITY_VELOCITY(v, vx, vy, vz)
    end
  end}

effect{id = "playerveh_lock", name = "Lock Player Inside Vehicle", file = "Vehs/VehsPlayerVehLock.cpp", duration = T,
  tick = function() if in_veh() then N.SET_VEHICLE_DOORS_LOCKED(veh_of(), 4) end end,
  stop = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_VEHICLE_DOORS_LOCKED(v, 1) end end}

effect{id = "player_forcedcinematiccam", name = "Cinematic Vehicle Cam", file = "Vehs/VehsCinematicCam.cpp", duration = T,
  tick = function()
    N.SET_PLAYER_CAN_DO_DRIVE_BY(pl(), false)
    N.SET_CINEMATIC_MODE_ACTIVE(true)
    disable(80)
    if in_veh() then disable(27) disable(0) end
  end,
  stop = function()
    N.SET_CINEMATIC_MODE_ACTIVE(false)
    N.SET_PLAYER_CAN_DO_DRIVE_BY(pl(), true)
  end}

effect{id = "vehs_invincible", name = "All Vehicles Are Invulnerable", file = "Vehs/VehsInvincible.cpp", duration = T,
  tick = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_ENTITY_INVINCIBLE(v, true) end end,
  stop = function() for _, v in ipairs(M.GetAllVehicles()) do N.SET_ENTITY_INVINCIBLE(v, false) end end}

effect{id = "veh_poptire", name = "Random Tire Popping", file = "Vehs/VehsPopTiresRandom.cpp", author = "Lucas7yoshi, modified", duration = SH,
  start = function(self) self.s.last = now() end,
  tick = function(self)
    local t = now()
    if self.s.last >= t - 1750 then return end
    self.s.last = t
    for _, v in ipairs(M.GetAllVehicles()) do
      for _, tyre in ipairs(TYRES) do
        if rint(0, 1) == 1 then
          N.SET_VEHICLE_TYRES_CAN_BURST(v, true)
          N.SET_VEHICLE_TYRE_BURST(v, tyre, true, 1000.0)
        else
          N.SET_VEHICLE_TYRE_FIXED(v, tyre)
        end
      end
    end
  end}

effect{id = "playerveh_despawn", name = "Remove Current Vehicle", file = "Vehs/VehsPlayerVehDespawn.cpp", duration = 0,
  start = function()
    local p = me()
    if not in_veh(p) then return end
    local v = veh_of(p)
    local peds = {}
    for seat = -1, vehicle_seats(v) - 2 do
      if not Nb.IS_VEHICLE_SEAT_FREE(v, seat) then
        local ped = N.GET_PED_IN_VEHICLE_SEAT(v, seat)
        N.CLEAR_PED_TASKS_IMMEDIATELY(ped)
        N.SET_PED_TO_RAGDOLL(ped, 5000, 5000, 0, true, true, false)
        peds[#peds + 1] = ped
      end
    end
    local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(v)
    N.SET_ENTITY_AS_MISSION_ENTITY(v, true, true)
    N.DELETE_VEHICLE(native.ref(v))
    wait(0)
    for _, ped in ipairs(peds) do N.SET_ENTITY_VELOCITY(ped, vx, vy, vz) end
  end}

effect{id = "vehs_cruise_control", name = "Cruise Control", file = "Vehs/VehsCruiseControl.cpp", author = "Last0xygen", duration = SH,
  start = function(self) self.s.vel = -1.0 end,
  tick = function(self)
    local s, p = self.s, me()
    if not in_veh(p) then s.vel = -1.0; return end
    local v = veh_of(p)
    if not Nb.IS_VEHICLE_ON_ALL_WHEELS(v) then return end
    local speed = Nf.GET_ENTITY_SPEED(v)
    if speed > s.vel or speed < s.vel / 2 or speed < 1 then
      s.vel = speed
    elseif speed < s.vel then
      local _, fy = Nv.GET_ENTITY_SPEED_VECTOR(v, true)
      N.SET_VEHICLE_FORWARD_SPEED(v, fy < 0 and -s.vel or s.vel)
    end
  end}

-- Misc / world ---------------------------------------------------------------------------------

effect{id = "misc_airstrike", name = "Airstrike Inbound", file = "Misc/MiscAirstrike.cpp", author = "Last0xygen", duration = T,
  start = function(self)
    self.s.hash, self.s.last = joaat("WEAPON_AIRSTRIKE_ROCKET"), 0
    if not load_weapon_asset(self.s.hash) then M.skip("WEAPON_AIRSTRIKE_ROCKET asset did not load") end
  end,
  tick = function(self)
    local t = now()
    if t - self.s.last <= 1000 then return end
    self.s.last = t
    local px, py, pz = coords(me())
    local sx, sy, sz = px + rfloat(-10.0, 10.0), py + rfloat(-10.0, 10.0), pz + rfloat(-10.0, 10.0)
    local tx, ty, tz = px + rfloat(-50.0, 50.0), py + rfloat(-50.0, 50.0), pz + rfloat(-50.0, 50.0)
    local gz = native.ref()
    if Nb.GET_GROUND_Z_FOR_3D_COORD(tx, ty, tz, gz) then
      N.SHOOT_SINGLE_BULLET_BETWEEN_COORDS(sx, sy, sz + 200.0, tx, ty, gz:float(), 200, true, self.s.hash, 0,
        true, false, 5000.0)
    end
  end,
  stop = function(self) N.REMOVE_WEAPON_ASSET(self.s.hash) end}

effect{id = "world_blackout", name = "Blackout", file = "Misc/MiscBlackout.cpp", duration = T,
  start = function() N.SET_CLOCK_TIME(0, 0, 0) end,
  tick = function() N.SET_ARTIFICIAL_LIGHTS_STATE(true) end,
  stop = function() N.SET_ARTIFICIAL_LIGHTS_STATE(false) end}

effect{id = "misc_fireworks", name = "Fireworks!", file = "Misc/MiscFireworks.cpp", author = "yzimroni", duration = T,
  start = function(self)
    N.SET_CLOCK_TIME(0, 0, 0)
    local gun = pick_weapon("WEAPON_FIREWORK")
    if gun ~= 0 then
      for _, ped in ipairs(M.GetAllPeds(true)) do N.GIVE_WEAPON_TO_PED(ped, gun, 9999, true, true) end
    end
    -- proj_indep_firework_v2 came with a later update; the 2014 Independence Day asset is the fallback.
    self.s.last = 0
    if load_ptfx("proj_indep_firework_v2", 1500) then
      self.s.asset = "proj_indep_firework_v2"
      self.s.fx = {"scr_firework_indep_ring_burst_rwb", "scr_firework_indep_spiral_burst_rwb"}
    elseif load_ptfx("proj_indep_firework", 1500) then
      self.s.asset = "proj_indep_firework"
      self.s.fx = {"scr_indep_firework_starburst", "scr_indep_firework_trailburst"}
    else
      M.skip("no firework particle asset")
    end
  end,
  tick = function(self)
    local t = now()
    if t - self.s.last <= 500 then return end
    self.s.last = t
    local px, py, pz = coords(me())
    local x, y, z = px + rfloat(-220.0, 220.0), py + rfloat(-220.0, 220.0), pz + rfloat(50.0, 150.0)
    if use_ptfx(self.s.asset) then
      N.START_PARTICLE_FX_NON_LOOPED_AT_COORD(self.s.fx[rint(1, 2)], x, y, z, 0.0, 0.0, 0.0, 2.0, true, true, true)
    end
    -- The original adds explosion type 38 (fireworks) for the bang; a grenade one does here.
    N.ADD_EXPLOSION(x, y, z, 0, 1.0, true, true, 1.0)
  end}

effect{id = "player_moneydrops", name = "Money Rain", file = "Misc/MiscMoneyRain.cpp", duration = T,
  start = function(self) self.s.model = M.LoadModel("prop_money_bag_01"); self.s.last = 0 end,
  tick = function(self)
    local t = now()
    if t - self.s.last < 100 then return end  -- the original drops one per frame
    self.s.last = t
    local x, y, z = coords(me())
    N.CREATE_AMBIENT_PICKUP(joaat("PICKUP_MONEY_SECURITY_CASE"), x + rint(-20, 20), y + rint(-20, 20),
      z + rint(5, 10), 0, 1000, self.s.model, false, true)
  end,
  stop = function(self) N.SET_MODEL_AS_NO_LONGER_NEEDED(self.s.model) end}

effect{id = "misc_onebullet", name = "One Bullet Mags", file = "Misc/MiscOneShot.cpp", author = "Lucas7yoshi, modified", duration = T,
  tick = function()
    for _, ped in ipairs(M.GetAllPeds()) do
      if Nb.IS_PED_ARMED(ped, 7) then
        local w, ammo = native.ref(), native.ref()
        N.GET_CURRENT_PED_WEAPON(ped, w, true)
        N.GET_AMMO_IN_CLIP(ped, w:int(), ammo)
        if ammo:int() > 1 then
          N.ADD_AMMO_TO_PED(ped, w:int(), ammo:int() - 1)
          N.SET_AMMO_IN_CLIP(ped, w:int(), 1)
        end
      end
    end
  end}

local function ghost_alpha(e)
  return math.floor(((math.sin(e * 20 + now() // 125) + 1) / 2) * 255)
end
effect{id = "misc_ghost_world", name = "Ghost Town", file = "Misc/MiscGhostWorld.cpp", author = "Gorakh", duration = T,
  tick = function()
    for _, ped in ipairs(M.GetAllPeds()) do N.SET_ENTITY_ALPHA(ped, ghost_alpha(ped), false) end
    for _, v in ipairs(M.GetAllVehicles()) do N.SET_ENTITY_ALPHA(v, ghost_alpha(v), false) end
  end,
  stop = function()
    for _, ped in ipairs(M.GetAllPeds()) do N.RESET_ENTITY_ALPHA(ped) end
    for _, v in ipairs(M.GetAllVehicles()) do N.RESET_ENTITY_ALPHA(v) end
  end}

effect{id = "misc_go_to_jail", name = "Bad Boys", file = "Misc/MiscGoToJail.cpp", author = "Rylxnd", duration = 0,
  start = function()
    local p = me()
    local x, y, z = coords(p)
    local car = M.CreatePoolVehicle("police2", x, y, z, Nf.GET_ENTITY_HEADING(p))
    local cop = M.CreatePoolPedInsideVehicle(car, 4, "s_m_y_cop_01", -1)
    N.SET_PED_INTO_VEHICLE(p, car, 1)
    N.SET_VEHICLE_SIREN(car, true)
    N.TASK_VEHICLE_DRIVE_TO_COORD_LONGRANGE(cop, car, 473.1, -1023.5, 28.1, 9999.0, 537395716, 10.0)
    N.SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(cop, true)
  end}

effect{id = "misc_random_waypoint", name = "Set Random Waypoint", file = "Misc/MiscRandomWaypoint.cpp", author = "Netux", duration = 0,
  start = function()
    local x, y
    for _ = 1, 50 do
      x, y = rfloat(-3747.0, 4500.0), rfloat(-4400.0, 8022.0)
      if not has("TEST_VERTICAL_PROBE_AGAINST_ALL_WATER") then break end
      if not Nb.TEST_VERTICAL_PROBE_AGAINST_ALL_WATER(x, y, 0.0, 0, native.ref()) then break end
    end
    N.SET_NEW_WAYPOINT(x, y)
    N.REFRESH_WAYPOINT()
  end}

effect{id = "misc_nowaypoint", name = "Remove Waypoint", file = "Misc/MiscNoWaypoint.cpp", author = "Rylxnd", duration = 0,
  start = function() N.SET_WAYPOINT_OFF() end}  -- the original's _DELETE_WAYPOINT

effect{id = "invertvelocity", name = "Invert Current Velocity", file = "Misc/MiscInvertVelocity.cpp", duration = 0,
  start = function()
    local list = M.GetAllPeds(true)
    for _, v in ipairs(M.GetAllVehicles()) do list[#list + 1] = v end
    for _, e in ipairs(list) do
      local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(e)
      N.SET_ENTITY_VELOCITY(e, -vx, -vy, -vz)
    end
  end}

effect{id = "misc_boost_velocity", name = "Speed Boost", file = "Misc/MiscBoostVelocity.cpp", author = "Gorakh", duration = 0,
  start = function()
    local list = M.GetAllPeds(true)
    for _, v in ipairs(M.GetAllVehicles()) do list[#list + 1] = v end
    for _, e in ipairs(list) do
      local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(e)
      N.SET_ENTITY_VELOCITY(e, vx * 5.0, vy * 5.0, vz * 5.0)
    end
  end}

local function place_ramp(ramp, ref_entity)
  N.PLACE_OBJECT_ON_GROUND_PROPERLY(ramp)
  local rx, ry, rz = coords(ramp)
  N.SET_ENTITY_COORDS(ramp, rx, ry, rz - 0.3, true, true, true, false)
  local roll = has("GET_ENTITY_ROLL") and Nf.GET_ENTITY_ROLL(ref_entity) or 0.0
  N.SET_ENTITY_ROTATION(ramp, Nf.GET_ENTITY_PITCH(ref_entity), -roll, Nf.GET_ENTITY_HEADING(ref_entity), 0, true)
end

effect{id = "misc_superstunt", name = "Super Stunt", file = "Misc/MiscSuperStunt.cpp", author = "Last0xygen", duration = 0,
  start = function()
    local p = me()
    local rx, ry, rz = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(p, 0.0, 5.0, 0.0)
    local veh = veh_of(p)
    if veh == 0 or not Nb.IS_PED_IN_VEHICLE(p, veh, true) then
      local x, y, z = coords(p)
      veh = M.CreateTempVehicle("adder", x, y, z, Nf.GET_ENTITY_HEADING(p))
      N.SET_PED_INTO_VEHICLE(p, veh, -1)
    end
    local ramp = M.CreatePoolProp("prop_mp_ramp_03", rx, ry, rz, false)
    place_ramp(ramp, veh)
    local fx, fy, fz = Nv.GET_ENTITY_FORWARD_VECTOR(veh)
    N.SET_ENTITY_VELOCITY(veh, fx * 7000.0, fy * 7000.0, fz * 7000.0)
    N.SET_ENTITY_INVINCIBLE(p, true)
    N.SET_ENTITY_INVINCIBLE(veh, true)
    wait(500)
    N.SET_ENTITY_INVINCIBLE(p, false)
    if exists(veh) then N.SET_ENTITY_INVINCIBLE(veh, false) end
  end}

effect{id = "misc_rampjam", name = "Ramp Jam", file = "Misc/MiscRampJam.cpp", author = "ProfessorBiddle, modified", duration = T,
  start = function() M.LoadModel("prop_mp_ramp_02") end,
  tick = function()
    local p = me()
    if not in_veh(p) then return end
    local veh = veh_of(p)
    if not Nb.IS_VEHICLE_ON_ALL_WHEELS(veh) then return end
    M.DisplayHelpText("Press ~INPUT_JUMP~ to do a sick ramp jump in your vehicle.")
    if Nb.IS_CONTROL_JUST_PRESSED(0, 22) then
      N.APPLY_FORCE_TO_ENTITY(veh, 0, 0.0, 850.0, 0.0, 0.0, 0.0, 0.0, 0, true, true, true, false, true)
      local rx, ry, rz = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(p, 0.0, 4.0, 0.0)
      local ramp = N.CREATE_OBJECT(joaat("prop_mp_ramp_02"), rx, ry, rz, false, false, true)
      place_ramp(ramp, p)
      N.SET_ENTITY_AS_NO_LONGER_NEEDED(native.ref(ramp))
    end
  end,
  stop = function() N.SET_MODEL_AS_NO_LONGER_NEEDED(joaat("prop_mp_ramp_02")) end}

effect{id = "world_blackhole", name = "Black Hole", file = "Misc/MiscBlackHole.cpp", duration = SH, kills = true,
  start = function(self)
    local x, y, z = coords(me())
    self.s.x, self.s.y, self.s.z = x + rint(-1000, 1000), y + rint(-1000, 1000), z + rint(400, 800)
    self.s.r = 0.0
  end,
  tick = function(self)
    local s = self.s
    if s.r < 200.0 then s.r = s.r + 0.2 + Nf.GET_FRAME_TIME() end
    -- _DRAW_SPHERE is a later command; a sphere marker (type 28) is the 2014 equivalent.
    N.DRAW_MARKER(28, s.x, s.y, s.z, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, s.r, s.r, s.r, 0, 0, 0, 255,
      false, false, 2, false, nil, nil, false)
    N.SHAKE_GAMEPLAY_CAM("LARGE_EXPLOSION_SHAKE", 0.1 * s.r / 200.0)
    local list = M.GetAllPeds()
    for _, v in ipairs(M.GetAllVehicles()) do list[#list + 1] = v end
    local own = veh_of()
    for _, e in ipairs(list) do
      if exists(e) then
        local x, y, z = coords(e)
        if (e ~= own and not Nb.IS_ENTITY_A_MISSION_ENTITY(e)) or Nf.GET_ENTITY_HEIGHT_ABOVE_GROUND(e) > 2.0 then
          local vx, vy, vz = Nv.GET_ENTITY_VELOCITY(e)
          N.APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(e, 0, (s.x - x) - 2.0 * vx, (s.y - y) - 2.0 * vy,
            (s.z - z) - 2.0 * vz, true, false, true, true)
        end
        if math.sqrt((x - s.x) ^ 2 + (y - s.y) ^ 2 + (z - s.z) ^ 2) < s.r then
          if Nb.IS_ENTITY_A_PED(e) then N.SET_ENTITY_HEALTH(e, 0)
          elseif Nb.IS_ENTITY_A_VEHICLE(e) then N.EXPLODE_VEHICLE(e, true, false) end
          local is_player = Nb.IS_ENTITY_A_PED(e) and Nb.IS_PED_A_PLAYER(e)
          if not Nb.IS_ENTITY_A_MISSION_ENTITY(e) and not is_player then
            N.SET_ENTITY_AS_MISSION_ENTITY(e, true, true)
            N.DELETE_ENTITY(native.ref(e))
          end
        end
      end
    end
  end,
  stop = function() N.STOP_GAMEPLAY_CAM_SHAKING(true) end}

effect{id = "misc_earthquake", name = "Earthquake", file = "Misc/MiscEarthquake.cpp", author = "Lucas7yoshi, modified", duration = SH,
  -- Memory::ApplyForceToEntity in the original; the APPLY_FORCE_TO_ENTITY command takes the same arguments.
  tick = function()
    N.SHAKE_GAMEPLAY_CAM("LARGE_EXPLOSION_SHAKE", 0.05)
    local shook = rfloat(-9.0, 7.0)
    local list = {}
    for _, v in ipairs(M.GetAllVehicles()) do
      local m = N.GET_ENTITY_MODEL(v)
      if not Nb.IS_THIS_MODEL_A_HELI(m) and not Nb.IS_THIS_MODEL_A_PLANE(m) then list[#list + 1] = v end
    end
    for _, ped in ipairs(M.GetAllPeds()) do list[#list + 1] = ped end
    for _, e in ipairs(list) do
      N.APPLY_FORCE_TO_ENTITY(e, 1, 0.0, 0.0, shook, 0.0, 0.0, 0.0, 0, true, true, true, false, true)
    end
  end,
  stop = function() N.STOP_GAMEPLAY_CAM_SHAKING(true) end}

local METEORS = {"prop_asteroid_01", "prop_test_boulder_01", "prop_test_boulder_02", "prop_test_boulder_03",
  "prop_test_boulder_04"}
effect{id = "meteorrain", name = "Meteor Shower", file = "Misc/MiscMeteorRain.cpp", duration = T,
  start = function(self)
    local s = self.s
    s.models, s.list, s.last, s.last2 = {}, {}, 0, 0
    for _, m in ipairs(METEORS) do
      if Nb.IS_MODEL_IN_CDIMAGE(joaat(m)) then s.models[#s.models + 1] = joaat(m) end
    end
    if #s.models == 0 then M.skip("no meteor models") end
  end,
  tick = function(self)
    local s, t = self.s, now()
    local px, py, pz = coords(me())
    if #s.list < 20 and t > s.last + 200 then
      s.last = t
      local m = s.models[rint(1, #s.models)]
      N.REQUEST_MODEL(m)
      if Nb.HAS_MODEL_LOADED(m) then
        local obj = N.CREATE_OBJECT(m, px + rint(-100, 100), py + rint(-100, 100), pz + rint(25, 50), false, false, true)
        N.SET_OBJECT_PHYSICS_PARAMS(obj, 100000.0, 1.0, 1.0, 0.0, 0.0, 0.5, 0.0, 0.0, 0.0, 0.0, 0.0)
        N.APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(obj, 0, 50.0, 0.0, -10000.0, true, false, true, true)
        N.SET_MODEL_AS_NO_LONGER_NEEDED(m)
        s.list[#s.list + 1] = {obj = obj, life = 5}
      end
    end
    local second = s.last2 < t - 1000
    for i = #s.list, 1, -1 do
      local m = s.list[i]
      local keep = false
      if exists(m.obj) and m.life > 0 then
        local x, y, z = coords(m.obj)
        if math.sqrt((x - px) ^ 2 + (y - py) ^ 2 + (z - pz) ^ 2) < 400.0 then
          keep = true
          if second and Nb.HAS_ENTITY_COLLIDED_WITH_ANYTHING(m.obj) then m.life = m.life - 1 end
        end
      end
      if not keep then
        if exists(m.obj) then N.SET_ENTITY_AS_NO_LONGER_NEEDED(native.ref(m.obj)) end
        table.remove(s.list, i)
      end
    end
    if second then s.last2 = t end
  end,
  stop = function(self)
    for _, m in ipairs(self.s.list or {}) do
      if exists(m.obj) then N.SET_ENTITY_AS_NO_LONGER_NEEDED(native.ref(m.obj)) end
    end
  end}

effect{id = "lowgravity", name = "Low Gravity", file = "Misc/MiscGravityController.cpp", duration = SH,
  tick = function() N.SET_GRAVITY_LEVEL(1) end,
  stop = function() N.SET_GRAVITY_LEVEL(0) end}

effect{id = "verylowgravity", name = "Very Low Gravity", file = "Misc/MiscGravityController.cpp", duration = SH,
  tick = function() N.SET_GRAVITY_LEVEL(2) end,
  stop = function() N.SET_GRAVITY_LEVEL(0) end}

effect{id = "insanegravity", name = "Insane Gravity", file = "Misc/MiscGravityController.cpp", duration = SH,
  -- Memory::SetGravityLevel(200) has no command; the downward forces on peds (as the original) carry it.
  tick = function()
    for _, ped in ipairs(M.GetAllPeds()) do
      if not in_veh(ped) then
        N.SET_PED_TO_RAGDOLL(ped, 1000, 1000, 0, true, true, false)
        N.APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS(ped, 0, 0.0, 0.0, -75.0, false, false, true, false)
      end
    end
  end}

-- Screen -------------------------------------------------------------------------------------

effect{id = "no_hud", name = "No HUD", file = "Screen/ScreenNoHUD.cpp", duration = T,
  tick = function() N.HIDE_HUD_AND_RADAR_THIS_FRAME(); disable(199); disable(200) end}

effect{id = "no_radar", name = "No Radar", file = "Screen/ScreenNoRadar.cpp", duration = T,
  tick = function() N.DISPLAY_RADAR(false); disable(199); disable(200) end,
  stop = function() N.DISPLAY_RADAR(true) end}

effect{id = "player_heatvision", name = "Heat Vision", file = "Screen/ScreenHeatVision.cpp", duration = SH,
  tick = function() N.SET_SEETHROUGH(true) end,
  stop = function() N.SET_SEETHROUGH(false) end}

effect{id = "player_nightvision", name = "Night Vision", file = "Screen/ScreenNightVision.cpp", duration = T,
  tick = function() N.SET_NIGHTVISION(true) end,
  stop = function() N.SET_NIGHTVISION(false) end}

local function fov_cam_effect(id, name, file, duration, fov)
  effect{id = id, name = name, file = file, duration = duration,
    start = function(self)
      self.s.cam = N.CREATE_CAM("DEFAULT_SCRIPTED_CAMERA", true)
      N.RENDER_SCRIPT_CAMS(true, true, 700, true, true, true)
    end,
    tick = function(self)
      N.SET_CAM_ACTIVE(self.s.cam, true)
      local x, y, z = Nv.GET_GAMEPLAY_CAM_COORD()
      local rx, ry, rz = Nv.GET_GAMEPLAY_CAM_ROT(2)
      N.SET_CAM_PARAMS(self.s.cam, x, y, z, rx, ry, rz, fov, 0, 1, 1, 2)
    end,
    stop = function(self)
      if not self.s.cam then return end
      N.SET_CAM_ACTIVE(self.s.cam, false)
      N.RENDER_SCRIPT_CAMS(false, true, 700, true, true, true)
      N.DESTROY_CAM(self.s.cam, true)
      self.s.cam = nil
    end}
end
fov_cam_effect("player_binoculars", "Binoculars", "Screen/ScreenBinoculars.cpp", SH, 10.0)
fov_cam_effect("player_quake_fov", "Quake FOV", "Screen/ScreenQuakeFOV.cpp", T, 120.0)

local function timecycle_effect(id, name, modifier, duration, strength)
  effect{id = id, name = name, file = "Screen/ScreenTimecycModifierController.cpp", duration = duration,
    tick = function() start_timecycle(modifier, strength) end,
    stop = stop_timecycle}
end
timecycle_effect("screen_mexico", "Is This What Mexico Looks Like?", "trevorspliff", T)
timecycle_effect("screen_fog", "Extreme Fog", "prologue_ending_fog", SH)
timecycle_effect("screen_lowrenderdist", "Where Did Everything Go?", "Mp_apart_mid", SH)
timecycle_effect("screen_needglasses", "I Need Glasses", "hud_def_blur", SH)
timecycle_effect("timecycle_fuzzy", "Static", "Broken_camera_fuzz", SH, 0.5)

effect{id = "screen_lsd", name = "LSD", file = "Screen/ScreenTimecycModifierController.cpp", duration = SH,
  -- The original's ArenaEMP timecycle is a 2018 DLC one; drug_flying_base is the base game's trip look.
  tick = function()
    if not Nb.ANIMPOSTFX_IS_RUNNING("DrugsDrivingIn") then N.ANIMPOSTFX_PLAY("DrugsDrivingIn", -1, true) end
    start_timecycle("drug_flying_base")
    N.SET_AUDIO_SPECIAL_EFFECT_MODE(2)
    local p = me()
    N.SET_PED_IS_DRUNK(p, true)
    N.REQUEST_ANIM_SET(DRUNK_CLIPSET)
    if Nb.HAS_ANIM_SET_LOADED(DRUNK_CLIPSET) then N.SET_PED_MOVEMENT_CLIPSET(p, DRUNK_CLIPSET, 1.0) end
  end,
  stop = function()
    stop_timecycle()
    N.ANIMPOSTFX_STOP("DrugsDrivingIn")
    local p = me()
    N.RESET_PED_MOVEMENT_CLIPSET(p, 0.0)
    N.REMOVE_CLIP_SET(DRUNK_CLIPSET)
    N.SET_PED_IS_DRUNK(p, false)
  end}

-- Time ----------------------------------------------------------------------------------------

local function clock_effect(id, name, h)
  effect{id = id, name = name, file = "Time/TimeController.cpp", duration = 0,
    start = function() N.SET_CLOCK_TIME(h, 0, 0) end}
end
clock_effect("time_morning", "Set Time To Morning", 8)
clock_effect("time_evening", "Set Time To Evening", 18)
clock_effect("time_night", "Set Time To Night", 0)

effect{id = "time_quickday", name = "Timelapse", file = "Time/TimeController.cpp", duration = T,
  tick = function() N.ADD_TO_CLOCK_TIME(0, 1, 0) end}

effect{id = "time_superhot", name = "Superhot", file = "Time/TimeSuperhot.cpp", author = "Last0xygen", duration = T,
  start = function(self) self.s.last = 0 end,
  tick = function(self)
    local t = now()
    if t - self.s.last <= 100 then return end
    self.s.last = t
    local p, speed = me(), 1.0
    if not Nb.IS_PED_GETTING_INTO_A_VEHICLE(p) and not Nb.IS_PED_CLIMBING(p) and not Nb.IS_PED_DIVING(p)
        and not Nb.IS_PED_JUMPING_OUT_OF_VEHICLE(p) and not Nb.IS_PED_RAGDOLL(p) and not Nb.IS_PED_GETTING_UP(p) then
      speed = math.max(math.min(Nf.GET_ENTITY_SPEED(p), 4.0) / 4.0, 0.2)
    end
    N.SET_TIME_SCALE(speed)
  end,
  stop = function() N.SET_TIME_SCALE(1.0) end}

effect{id = "time_x02", name = "x0.2 Gamespeed", file = "Time/TimeGameSpeedController.cpp", duration = SH,
  -- Hooks::SetAudioPitchFromSpeedMult (audio pitch) is left out: it patches the game.
  tick = function() N.SET_TIME_SCALE(0.2) end,
  stop = function() N.SET_TIME_SCALE(1.0) end}

effect{id = "time_x05", name = "x0.5 Gamespeed", file = "Time/TimeGameSpeedController.cpp", duration = SH,
  tick = function() N.SET_TIME_SCALE(0.5) end,
  stop = function() N.SET_TIME_SCALE(1.0) end}

-- Weather -------------------------------------------------------------------------------------

local function weather_effect(id, name, weather)
  effect{id = id, name = name, file = "Weather/WeatherController.cpp", duration = 0,
    start = function() N.SET_WEATHER_TYPE_NOW(weather) end}
end
weather_effect("weather_extrasunny", "Extra Sunny Weather", "EXTRASUNNY")
weather_effect("weather_stormy", "Stormy Weather", "THUNDER")
weather_effect("weather_foggy", "Foggy Weather", "FOGGY")
weather_effect("weather_snowy", "Snowy Weather", "XMAS")

local WEATHERS = {"CLEAR", "EXTRASUNNY", "CLOUDS", "OVERCAST", "RAIN", "CLEARING", "THUNDER", "SMOG", "FOGGY", "XMAS",
  "SNOWLIGHT", "BLIZZARD"}
effect{id = "weather_randomizer", name = "Disco Weather", file = "Weather/WeatherController.cpp", duration = T,
  start = function(self) self.s.last = now() end,
  tick = function(self)
    local t = now()
    if self.s.last < t - 1000 then
      self.s.last = t
      N.SET_WEATHER_TYPE_NOW(WEATHERS[rint(1, #WEATHERS)])
    end
  end}

--- runner --------------------------------------------------------------------------------------

M.effects = effects
M.by_id = {}
for _, e in ipairs(effects) do
  assert(not M.by_id[e.id], "duplicate effect id " .. e.id)
  M.by_id[e.id] = e
end

M.active = {}  -- {eff, started, ends (ms, game.time), duration}

-- "ok" | "skip" | "fail", message
local function classify(err)
  if type(err) == "table" and err.skip then return "skip", err.skip end
  local s = tostring(err)
  local name = s:match("([%w_]+): no such script command")
  if name then return "skip", "missing native " .. name end
  return "fail", s
end

local function call(eff, phase, ...)
  local fn = eff[phase]
  if not fn then return "ok" end
  local ok, err = pcall(fn, eff, ...)
  if ok then return "ok" end
  local status, msg = classify(err)
  eff.last_status, eff.last_error = status, phase .. ": " .. msg
  log(string.format("chaos effect %s %s in %s: %s", eff.id, status == "skip" and "skipped" or "FAILED", phase, msg))
  return status, msg
end

function M.is_active(eff)
  eff = type(eff) == "string" and M.by_id[eff] or eff
  for _, a in ipairs(M.active) do if a.eff == eff then return a end end
end

local function remove_active(eff)
  for i, a in ipairs(M.active) do
    if a.eff == eff then table.remove(M.active, i) return a end
  end
end

-- Seconds an effect lasts (0 = one-shot).
function M.duration_of(eff)
  local d = eff.duration or 0
  if d == "timed" then return M.TIMED end
  if d == "short" then return M.SHORT end
  return d
end

-- Ends an effect early (or at its end). Returns its worst status this run: "ok" | "fail" | "skip".
function M.stop(eff)
  eff = type(eff) == "string" and M.by_id[eff] or eff
  if not eff then return "fail", "no such effect" end
  local a = remove_active(eff)
  if not a then return eff.last_status or "ok", eff.last_error end
  local st, msg = call(eff, "stop")
  if st ~= "ok" and eff.last_status == "ok" then eff.last_status, eff.last_error = st, msg end
  return eff.last_status, eff.last_error
end

function M.stop_all()
  for i = #M.active, 1, -1 do M.stop(M.active[i].eff) end
end

-- Starts an effect by id (or table). Runs its start (which may wait for models).
function M.start(id)
  local eff = type(id) == "string" and M.by_id[id] or id
  if not eff then return "fail", "no such effect: " .. tostring(id) end
  if M.is_active(eff) then M.stop(eff) end
  eff.last_status, eff.last_error = "ok", nil
  for _, n in ipairs(eff.needs or {}) do
    if not has(n) then
      eff.last_status, eff.last_error = "skip", "missing native " .. n
      log("chaos effect " .. eff.id .. " skipped: missing native " .. n)
      return "skip", eff.last_error
    end
  end
  eff.s = {}
  local st, msg = call(eff, "start")
  if st ~= "ok" then
    call(eff, "stop")  -- undo whatever the start did before it failed
    eff.last_status = st
    return st, msg
  end
  local dur = M.duration_of(eff)
  local t = game.time()
  -- One-shot effects stay in the list for a few seconds so the UI can show them.
  M.active[#M.active + 1] = {eff = eff, started = t, ends = t + (dur > 0 and dur or 6) * 1000, duration = dur}
  M.last_started = eff.id
  M.started_count = (M.started_count or 0) + 1
  return "ok"
end

-- 0..1 of the effect's time (Chaos Mod's GetEffectCompletionPercentage).
function M.GetEffectCompletionPercentage(eff)
  local a = M.is_active(eff)
  if not a then return 1.0 end
  return math.min(1.0, (game.time() - a.started) / (a.ends - a.started))
end

-- Every frame: samples the world, runs timers, ticks timed effects, ends expired ones.
-- A tick that fails ends its effect (so a broken effect can't spam the log every frame).
function M.update()
  M.sample_world(6, game.frame() % 30 == 0)
  run_timers()
  local t = game.time()
  for i = #M.active, 1, -1 do
    local a = M.active[i]
    if a and t >= a.ends then
      M.stop(a.eff)
    elseif a and a.duration > 0 and a.eff.tick then
      local st = call(a.eff, "tick")
      if st ~= "ok" then M.stop(a.eff) end
    end
  end
end

-- A random effect that isn't running, avoiding the last few picks.
local recent = {}
function M.pick_random()
  local candidates = {}
  for _, e in ipairs(effects) do
    if not M.is_active(e) and not recent[e.id] and e.last_status ~= "skip" then candidates[#candidates + 1] = e end
  end
  if #candidates == 0 then recent = {}; return effects[rint(1, #effects)] end
  local e = candidates[rint(1, #candidates)]
  recent[e.id] = true
  local n = 0
  for _ in pairs(recent) do n = n + 1 end
  if n > math.min(10, #effects // 2) then recent = {[e.id] = true} end
  return e
end

return M
