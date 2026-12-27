-- zombies.lua: a zombie apocalypse mode, ported from GTAZ (C#, SHVDN3) to the Lua host.
--
-- Based on GTAZ by Ruus Hardy (McThizzin), MIT License:
--   Copyright (c) 2026 Ruus Hardy (McThizzin)
--   Permission is hereby granted, free of charge, to any person obtaining a copy of this software
--   and associated documentation files (the "Software"), to deal in the Software without
--   restriction, including without limitation the rights to use, copy, modify, merge, publish,
--   distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the
--   Software is furnished to do so, subject to the following conditions:
--   The above copyright notice and this permission notice shall be included in all copies or
--   substantial portions of the Software.
--   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING
--   BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
--   NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
--   DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
--   OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
--
-- Ported by pm-rxtech for gtav-recomp. The menu opens from the port's Mods tab (L + R + Minus).
-- Core loop as in GTAZ: ambient zombies stream in around the player (walkers, night runners),
-- each runs the GTAZ state machine (wander -> chase -> attack), hordes march in on a timer,
-- cops and traffic can be switched off. Added for this port: nearby ambient peds turn into zombies.

local S = require("shvdn")
local Menu = require("menu")

local settings = {
  menu_key = "O",
  touch_button = game.platform() == "ios" or game.platform() == "android",       -- a small "Z" button on screen that opens the menu (phones)
  touch_x = 0.975, touch_y = 0.30,
  -- zombies
  target_count = 25,          -- ambient zombies to keep around (GTAZ: 80; the 360 has a smaller ped pool)
  max_zombies = 40,           -- all tracked zombies (ambient + converted + horde)
  spawn_radius = 120.0,       -- GTAZ: 200
  min_spawn_distance = 45.0,  -- GTAZ: 80
  despawn_radius = 220.0,     -- GTAZ: 300
  spawn_interval_ms = 700,    -- GTAZ: every 40 ticks, 2-4 at a time
  night_runners = true,
  night_runner_chance = 0.4,
  zombie_health = 200,        -- game ped health (100 = dead), 200 is a normal ped
  zombie_damage = 10,
  show_blips = true,
  sounds = true,
  infect_peds = true,         -- turn nearby ambient peds into zombies
  infect_radius = 60.0,
  infect_interval_ms = 1000,
  attack_peds = true,         -- zombies also go after non-zombie peds
  -- hordes
  hordes = true,
  horde_interval_min = 15,
  horde_size = 15,            -- GTAZ: 20 (wandering), 40 (night)
  horde_night_size = 25,
  horde_night_chance = 0.5,
  horde_spawn_min = 100.0, horde_spawn_max = 180.0,
  horde_despawn = 350.0,
  horde_runner_chance = 0.15,
  -- world
  no_cops = true,
  no_traffic = true,          -- no ambient vehicles
  no_ambient_peds = false,    -- no ambient pedestrians (GTAZ clears them; then nothing is left to infect)
  disable_phone = false,
  disable_character_switch = true,
  -- HUD
  hud = true,
}

-- Test hooks / shared state: lib/zombies_shared.lua (optional; any table works).
local okshared, shared = pcall(require, "zombies_shared")
if not okshared or type(shared) ~= "table" then shared = {} end

--- helpers ---------------------------------------------------------------------------------------

local errors = {}
local function report(err)
  err = tostring(err)
  local t = game.time()
  if not errors[err] or t - errors[err] > 10000 then
    errors[err] = t
    log("error: " .. err)
  end
end
local function try(fn, ...)
  local ok, err = pcall(fn, ...)
  if not ok then report(err) end
  return ok, err
end

local exists_cache = {}
local function has(name)
  local v = exists_cache[name]
  if v == nil then
    v = native.exists(name) and true or false
    exists_cache[name] = v
  end
  return v
end
local function first(...)
  for _, n in ipairs({...}) do if has(n) then return n end end
end

local function me() return N.PLAYER_PED_ID() end
local function player() return N.PLAYER_ID() end
local function dist3(ax, ay, az, bx, by, bz) return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2 + (az - bz) ^ 2) end
local function dist2(ax, ay, bx, by) return math.sqrt((ax - bx) ^ 2 + (ay - by) ^ 2) end
local function pos(e) return Nv.GET_ENTITY_COORDS(e, true) end
local function alive(e) return e ~= 0 and Nb.DOES_ENTITY_EXIST(e) and not Nb.IS_ENTITY_DEAD(e) end

local function release(e)
  if e == 0 or not Nb.DOES_ENTITY_EXIST(e) then return end
  local name = first("SET_PED_AS_NO_LONGER_NEEDED", "SET_ENTITY_AS_NO_LONGER_NEEDED")
  if name then native.call(name, native.ref(e)) end
end
local function delete(e)
  if e == 0 or not Nb.DOES_ENTITY_EXIST(e) then return end
  N.SET_ENTITY_AS_MISSION_ENTITY(e, true, true)
  N.DELETE_ENTITY(native.ref(e))
end
local function remove_blip(b)
  if b and b ~= 0 and Nb.DOES_BLIP_EXIST(b) then N.REMOVE_BLIP(native.ref(b)) end
end
local function blip_name(b, text)
  N.BEGIN_TEXT_COMMAND_SET_BLIP_NAME("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text)
  N.END_TEXT_COMMAND_SET_BLIP_NAME(b)
end


local function touch_button(label, x, y, root)
  if Menu.IsOpen() then return end
  local w, h = 0.035, 0.055
  S.UI.DrawRect(x, y, w, h, 0, 0, 0, 150)
  S.UI.DrawText(label, x, y - 0.02, 0.5, 255, 255, 255, 230, 4, true)
  if mouse.pressed("left") then
    local mx, my = mouse.pos()
    if math.abs(mx - x) <= w / 2 and math.abs(my - y) <= h / 2 then
      Menu.Open(root)
    end
  end
end

--- zombie setup (GTAZ PedExtensions) ----------------------------------------------------------

local GROUP_NAME = "GTAZ_INFECTED"
local infected_group = 0

-- The GTAZ zombie clipset is from a later update; the 360 build falls back to a very drunk walk.
local CLIPSETS = {"clipset@anim@ingame@move_m@zombie@core", "move_m@drunk@verydrunk", "move_m@drunk@moderatedrunk"}
local ATTACK_DICT = "anim@ingame@melee@unarmed@streamed_variations_zombie"
local ATTACK_ANIMS = {"heavy_punch_b_var_2", "heavy_punch_c_var_1", "heavy_punch_b_var_1", "heavy_punch_a_var_1"}
local clipset, attack_anims_ok = nil, false
local assets = {start = nil, done = false}
local apply_clipset_to_all  -- defined below

-- Streams the clipset/anim candidates without blocking (a menu action must not wait seconds):
-- after 3 s, or as soon as the first choice is in, the best loaded clipset is used.
local function assets_tick(now)
  if assets.done then return end
  local req = first("REQUEST_CLIP_SET", "REQUEST_ANIM_SET")
  local loaded = first("HAS_CLIP_SET_LOADED", "HAS_ANIM_SET_LOADED")
  assets.start = assets.start or now
  if req then for _, cs in ipairs(CLIPSETS) do native.call(req, cs) end end
  N.REQUEST_ANIM_DICT(ATTACK_DICT)
  local first_ok = loaded and native.callb(loaded, CLIPSETS[1])
  if not first_ok and now - assets.start < 3000 then return end
  assets.done = true
  if loaded then
    for _, cs in ipairs(CLIPSETS) do
      if native.callb(loaded, cs) then clipset = cs break end
    end
  end
  attack_anims_ok = Nb.HAS_ANIM_DICT_LOADED(ATTACK_DICT)
  log("zombie walk clipset: " .. tostring(clipset) .. ", zombie attack anims: " .. tostring(attack_anims_ok))
  if clipset then apply_clipset_to_all() end
end

local function setup_relationships()
  local r = native.ref()
  N.ADD_RELATIONSHIP_GROUP(GROUP_NAME, r)
  infected_group = r:int()
  if infected_group == 0 then infected_group = joaat(GROUP_NAME) end
  local function hate(g)
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, infected_group, g)
    N.SET_RELATIONSHIP_BETWEEN_GROUPS(5, g, infected_group)
  end
  hate(N.GET_PED_RELATIONSHIP_GROUP_HASH(me()))
  for _, g in ipairs({"PLAYER", "CIVMALE", "CIVFEMALE", "COP", "SECURITY_GUARD", "PRIVATE_SECURITY",
                      "FIREMAN", "MEDIC", "ARMY", "GANG_1", "GANG_2", "GANG_9", "GANG_10", "AMBIENT_GANG_LOST",
                      "AMBIENT_GANG_MEXICAN", "AMBIENT_GANG_FAMILY", "AMBIENT_GANG_BALLAS", "AMBIENT_GANG_MARABUNTE",
                      "AMBIENT_GANG_CULT", "AMBIENT_GANG_SALVA", "AMBIENT_GANG_WEICHENG", "AMBIENT_GANG_HILLBILLY",
                      "DEALER", "HATES_PLAYER", "NO_RELATIONSHIP"}) do
    hate(joaat(g))
  end
  N.SET_RELATIONSHIP_BETWEEN_GROUPS(0, infected_group, infected_group)
  shared.group = infected_group
end

-- GTAZ MakeZombieLike, with the config flags that exist in a 2014 build (all below 300).
local function make_zombie_like(ped)
  if has("SET_PED_CAN_PLAY_GESTURE_ANIMS") then N.SET_PED_CAN_PLAY_GESTURE_ANIMS(ped, false) end
  N.SET_PED_KEEP_TASK(ped, true)
  N.SET_BLOCKING_OF_NON_TEMPORARY_EVENTS(ped, true)
  for _, f in ipairs({{223, false}, {166, false}, {224, false}, {225, false}, {145, true}, {281, true},
                      {118, false}, {208, true}, {39, true}, {146, true}}) do
    N.SET_PED_CONFIG_FLAG(ped, f[1], f[2])
  end
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 0, false)
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 5, true)
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 46, true)
  if has("SET_PED_FLEE_ATTRIBUTES") then N.SET_PED_FLEE_ATTRIBUTES(ped, 0, false) end
  N.SET_PED_CAN_EVASIVE_DIVE(ped, false)
  if has("SET_PED_PATH_MAY_ENTER_WATER") then N.SET_PED_PATH_MAY_ENTER_WATER(ped, false) end
  N.SET_PED_PATH_PREFER_TO_AVOID_WATER(ped, true)
  N.SET_PED_PATH_CAN_USE_LADDERS(ped, false)
  N.REMOVE_ALL_PED_WEAPONS(ped, true)
  N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, infected_group)
  if clipset then
    N.SET_PED_MOVEMENT_CLIPSET(ped, clipset, 0.25)
    if has("SET_PED_STRAFE_CLIPSET") then N.SET_PED_STRAFE_CLIPSET(ped, clipset) end
  end
  N.STOP_PED_SPEAKING(ped, true)
  N.DISABLE_PED_PAIN_AUDIO(ped, true)
  N.SET_ENTITY_MAX_HEALTH(ped, settings.zombie_health)
  N.SET_ENTITY_HEALTH(ped, settings.zombie_health)
  -- GTAZ ApplyZombieFaceGore
  if has("APPLY_PED_DAMAGE_PACK") then
    N.APPLY_PED_DAMAGE_PACK(ped, "BigHitByVehicle", 0.0, 0.6)
    N.APPLY_PED_DAMAGE_PACK(ped, "ExplosionMed", 0.0, 0.6)
  end
end

--- state -------------------------------------------------------------------------------------

local enabled = false
local zombies = {}        -- list of zombie records
local by_ped = {}         -- ped handle -> record
local queue = {}          -- pending spawns {x, y, z, runner, horde, t}
local hordes = {}
local stats = {kills = 0, best_kills = 0, run_start = 0, best_time = 0, hordes_cleared = 0, deaths = 0}
local next_spawn, next_infect, next_horde = 0, 0, 0
local was_night, night_fired = false, false
local frame = 0

shared.zombies = by_ped
shared.stats = stats

local WALKER_MODELS = {"a_m_m_tramp_01", "a_f_m_tramp_01", "a_m_m_skidrow_01", "a_f_m_skidrow_01",
  "a_m_y_methhead_01", "a_m_m_hillbilly_01", "a_m_m_hillbilly_02", "a_m_m_trampbeac_01", "g_m_y_strpunk_01",
  "a_m_y_business_01", "a_m_y_hippy_01", "a_m_m_tranvest_02", "mp_f_deadhooker", "g_m_m_zombie_01"}
local RUNNER_MODELS = {"u_m_y_zombie_01", "a_m_y_juggalo_01", "ig_zombie_dj_01", "g_m_m_zombie_04", "g_m_m_zombie_05"}
local valid_models = {}
local function pick_model(list)
  local key = tostring(list)
  if not valid_models[key] then
    local v = {}
    for _, m in ipairs(list) do
      if Nb.IS_MODEL_IN_CDIMAGE(joaat(m)) then v[#v + 1] = joaat(m) end
    end
    if #v == 0 then v = {joaat("a_m_m_tramp_01")} end
    valid_models[key] = v
  end
  local v = valid_models[key]
  return v[math.random(#v)]
end

local function is_night()
  local h = N.GET_CLOCK_HOURS()
  return h >= 20 or h <= 5
end

-- GTAZ SpawnUtils.FindSafePosition: a navmesh point on the ground minDist..maxDist away.
-- GET_SAFE_COORD_FOR_PED on the 360 build can return true with 0,0,0: accept a result only within
-- 30 m of the point asked for.
local function safe_coord(x, y, z)
  local out = native.ref()
  if Nb.GET_SAFE_COORD_FOR_PED(x, y, z, false, out, 14) then
    local sx, sy, sz = out:vec()
    if (sx ~= 0.0 or sy ~= 0.0) and (sx - x) ^ 2 + (sy - y) ^ 2 < 900.0 then return sx, sy, sz end
  end
end

local function find_safe_position(ax, ay, az, min_d, max_d)
  local fx, fy, fz
  for _ = 1, 4 do
    local a = math.random() * math.pi * 2
    local d = min_d + math.random() * (max_d - min_d)
    local x, y = ax + math.cos(a) * d, ay + math.sin(a) * d
    local z = az + 100.0
    local r = native.ref()
    if Nb.GET_GROUND_Z_FOR_3D_COORD(x, y, 1000.0, r) then
      local gz = r:float()
      if gz > -100.0 and gz < 1000.0 then z = gz + 1.0 end
    end
    local sx, sy, sz = safe_coord(x, y, z)
    if sx then
      if not fx then fx, fy, fz = sx, sy, sz end
      local g = native.ref()
      if Nb.GET_GROUND_Z_FOR_3D_COORD(sx, sy, sz + 2.0, g) and math.abs(sz - g:float()) <= 4.5 then
        return sx, sy, sz
      end
    end
  end
  return fx, fy, fz
end

--- zombie records (GTAZ ZombieAI, WalkerAI, RunnerAI) ------------------------------------------

local function new_zombie(ped, kind, x, y, z, converted)
  local runner = kind == "runner"
  local zr = {
    ped = ped, kind = kind, converted = converted,
    state = "wander", last_state = nil, target = 0, follow_target = 0,
    ox = x, oy = y, oz = z,
    vision = runner and 60.0 or 40.0, hearing = runner and 40.0 or 25.0,
    attack_range = runner and 2.5 or 1.8, move_speed = runner and 1.8 or 0.8,
    walk_speed = runner and 2.0 or 1.0, wander_radius = runner and 40.0 or 25.0,
    interval = runner and 3 or 6, phase = math.random(0, 5),
    attack_ready = 0, wander_reissue = 0, stuck = 0, water_cd = 0, gurgle = game.time() + math.random(2000, 10000),
    horde = nil, march = nil,
  }
  make_zombie_like(ped)
  if settings.show_blips then
    zr.blip = N.ADD_BLIP_FOR_ENTITY(ped)
    N.SET_BLIP_COLOUR(zr.blip, 1)
    N.SET_BLIP_SCALE(zr.blip, 0.7)
    N.SET_BLIP_AS_SHORT_RANGE(zr.blip, true)
  end
  zombies[#zombies + 1] = zr
  by_ped[ped] = zr
  return zr
end

local function forget(i)
  local zr = zombies[i]
  remove_blip(zr.blip)
  zr.blip = nil
  by_ped[zr.ped] = nil
  if zr.horde then zr.horde.members[zr] = nil end
  table.remove(zombies, i)
end

local function los(a, b) return Nb.HAS_ENTITY_CLEAR_LOS_TO_ENTITY(a, b, 17) end

local function is_zombie_ped(p)
  return by_ped[p] ~= nil or N.GET_PED_RELATIONSHIP_GROUP_HASH(p) == infected_group
end

local function find_target(zr, zx, zy, zz)
  local pl = me()
  if alive(pl) then
    local px, py, pz = pos(pl)
    local d = dist3(zx, zy, zz, px, py, pz)
    if d <= zr.vision and los(zr.ped, pl) then return pl end
    if d <= zr.hearing * 2.0 then return pl end
  end
  if zr.horde or not settings.attack_peds then return 0 end
  -- GTAZ scans World.GetNearbyPeds; without pools, sample a random ambient ped nearby.
  local p = N.GET_RANDOM_PED_AT_COORD(zx, zy, zz, zr.vision, zr.vision, 10.0, -1)
  if p ~= 0 and p ~= zr.ped and alive(p) and not is_zombie_ped(p) and Nb.IS_PED_HUMAN(p) then
    local x, y, z = pos(p)
    local d = dist3(zx, zy, zz, x, y, z)
    if (d <= zr.vision and los(zr.ped, p)) or d <= zr.hearing then return p end
  end
  return 0
end

local function update_target(zr, zx, zy, zz)
  if not alive(zr.target) then
    local t = find_target(zr, zx, zy, zz)
    if t ~= 0 then
      zr.target = t
      if zr.state ~= "attack" then zr.state = "chase" end
    else
      zr.target = 0
      if zr.state == "attack" or zr.state == "chase" then zr.state = "wander" end
    end
  end
end

local function follow(zr)
  N.TASK_FOLLOW_TO_OFFSET_OF_ENTITY(zr.ped, zr.target, 0.0, 0.0, 0.0, zr.walk_speed, -1, zr.attack_range, true)
  zr.follow_target = zr.target
  zr.stuck = 0
end

local function on_attack(zr, d)
  local t = zr.target
  if d > zr.attack_range then return end
  if attack_anims_ok then
    if zr.anim and Nb.IS_ENTITY_PLAYING_ANIM(zr.ped, ATTACK_DICT, zr.anim, 3) then return end
    zr.anim = ATTACK_ANIMS[math.random(#ATTACK_ANIMS)]
    N.TASK_PLAY_ANIM(zr.ped, ATTACK_DICT, zr.anim, 8.0, -8.0, -1, 24, 0.0, false, false, false)
  elseif not zr.melee then
    -- No zombie swing anims in this build: let the game's unarmed melee play the hits.
    N.TASK_COMBAT_PED(zr.ped, t, 0, 16)
    zr.melee = true
  end
  if Nb.IS_PED_IN_ANY_VEHICLE(t, false) then
    local v = N.GET_VEHICLE_PED_IS_IN(t, false)
    if v ~= 0 then
      N.SET_VEHICLE_BODY_HEALTH(v, Nf.GET_VEHICLE_BODY_HEALTH(v) - settings.zombie_damage)
      N.SET_VEHICLE_ENGINE_HEALTH(v, Nf.GET_VEHICLE_ENGINE_HEALTH(v) - settings.zombie_damage)
    end
  else
    N.APPLY_DAMAGE_TO_PED(t, settings.zombie_damage, true)
  end
end

local function behave(zr, zx, zy, zz, now)
  local entered = zr.state ~= zr.last_state
  zr.last_state = zr.state
  local p = zr.ped
  if zr.state == "wander" then
    zr.melee = false
    local m = zr.march
    if m then
      local d = dist3(zx, zy, zz, m[1], m[2], m[3])
      if entered or zr.last_march ~= m then
        zr.last_march = m
        if d > 5.0 then
          N.TASK_GO_TO_COORD_ANY_MEANS(p, m[1], m[2], m[3], zr.walk_speed, 0, false, 0, 0.0)
          zr.stuck = 0
        end
      elseif d > 5.0 then
        if Nf.GET_ENTITY_SPEED(p) < 0.5 then
          zr.stuck = zr.stuck + 1
          if zr.stuck > 30 then
            zr.stuck = 0
            N.TASK_GO_TO_COORD_ANY_MEANS(p, m[1], m[2], m[3], zr.walk_speed, 0, false, 0, 0.0)
          end
        else
          zr.stuck = 0
        end
        N.SET_PED_MOVE_RATE_OVERRIDE(p, zr.move_speed)
      end
    elseif entered or now >= zr.wander_reissue then
      zr.wander_reissue = now + 2000
      N.TASK_WANDER_IN_AREA(p, zr.ox, zr.oy, zr.oz, zr.wander_radius, 0.0, 0.0)
    end
  elseif zr.state == "chase" then
    zr.melee = false
    if not alive(zr.target) then
      zr.target, zr.state = 0, "wander"
      return
    end
    local tx, ty, tz = pos(zr.target)
    local d = dist3(zx, zy, zz, tx, ty, tz)
    if d <= zr.attack_range then
      N.CLEAR_PED_TASKS(p)
      zr.state = "attack"
    elseif d > zr.vision * 3.0 then
      zr.target, zr.state = 0, "wander"
    else
      if entered or zr.follow_target ~= zr.target then follow(zr) end
      if Nf.GET_ENTITY_SPEED(p) < 0.5 then
        zr.stuck = zr.stuck + 1
        if zr.stuck > 30 then follow(zr) end
      else
        zr.stuck = 0
      end
      N.SET_PED_MOVE_RATE_OVERRIDE(p, zr.move_speed)
    end
  elseif zr.state == "attack" then
    if not alive(zr.target) then
      zr.target, zr.state = 0, "wander"
      return
    end
    local tx, ty, tz = pos(zr.target)
    local d = dist3(zx, zy, zz, tx, ty, tz)
    if d > zr.attack_range + 1.0 then
      N.CLEAR_PED_TASKS(p)
      zr.follow_target = 0
      zr.state = "chase"
    elseif now >= zr.attack_ready then
      on_attack(zr, d)
      zr.attack_ready = now + 1000
    end
  end
end

local GURGLES = {18, 19, 26, 31, 32, 0}
local PLAY_PAIN_SAFE = false  -- see update_zombie

-- Per frame for each zombie; returns "dead", "gone" or nil.
local function update_zombie(zr, now, px, py, pz)
  local p = zr.ped
  if not Nb.DOES_ENTITY_EXIST(p) then return "gone" end
  if Nb.IS_ENTITY_DEAD(p) then return "dead" end
  local zx, zy, zz = pos(p)
  if settings.sounds and now >= zr.gurgle then
    zr.gurgle = now + 10000
    -- Off on the 360: PLAY_PAIN with the PC mod's gurgle ids (18-32) read a missing entry of the
    -- 360's smaller pain table and crashed the game (zombies next to the player, 2026-12-07).
    if PLAY_PAIN_SAFE and dist2(zx, zy, px, py) < 45.0 and math.random(100) < 40 and has("PLAY_PAIN") then
      N.DISABLE_PED_PAIN_AUDIO(p, false)
      N.PLAY_PAIN(p, GURGLES[math.random(#GURGLES)], 0.0)
      N.DISABLE_PED_PAIN_AUDIO(p, true)
    end
  end
  -- Zombies don't swim: walk back to the nearest dry navmesh point.
  if Nb.IS_ENTITY_IN_WATER(p) then
    if now >= zr.water_cd then
      N.CLEAR_PED_TASKS_IMMEDIATELY(p)
      local out = native.ref()
      local dx, dy, dz = px, py, pz
      do local sx, sy, sz = safe_coord(zx, zy, zz) if sx then dx, dy, dz = sx, sy, sz end end
      N.TASK_GO_TO_COORD_ANY_MEANS(p, dx, dy, dz, 1.0, 0, false, 0, 0.0)
      zr.water_cd = now + 2000
      zr.last_state = nil
    end
    return
  end
  if (frame + zr.phase) % zr.interval ~= 0 then return end
  update_target(zr, zx, zy, zz)
  behave(zr, zx, zy, zz, now)
end

local function on_death(zr)
  local pl = me()
  local killer = N.GET_PED_SOURCE_OF_DEATH(zr.ped)
  local veh = Nb.IS_PED_IN_ANY_VEHICLE(pl, false) and N.GET_VEHICLE_PED_IS_IN(pl, false) or -1
  if killer == pl or killer == veh or Nb.HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(zr.ped, pl, true) then
    stats.kills = stats.kills + 1
    if stats.kills > stats.best_kills then stats.best_kills = stats.kills end
  end
  if clipset then N.SET_PED_MOVEMENT_CLIPSET(zr.ped, "move_m@generic", 0.0) end
  release(zr.ped)
end

--- spawning (GTAZ SpawnRequestQueue + ZombieSystem.EnqueueZombieSpawn) -------------------------

local function enqueue(x, y, z, runner, horde)
  queue[#queue + 1] = {x = x, y = y, z = z, runner = runner, horde = horde, t = game.time(),
                       model = pick_model(runner and RUNNER_MODELS or WALKER_MODELS)}
  if horde then horde.pending = horde.pending + 1 end
end

local function process_queue(now)
  local granted = 0
  local i = 1
  while i <= #queue and granted < 3 do
    local q = queue[i]
    -- Hordes get their own room on top of the ambient budget (GTAZ's budget rebalances for them).
    local cap = q.horde and settings.max_zombies + settings.horde_night_size or settings.max_zombies
    if #zombies >= cap or now - q.t > 8000 then
      if q.horde then q.horde.pending = q.horde.pending - 1 end
      table.remove(queue, i)
    else
      N.REQUEST_MODEL(q.model)
      if Nb.HAS_MODEL_LOADED(q.model) then
        local ped = N.CREATE_PED(26, q.model, q.x, q.y, q.z, math.random(0, 359) + 0.0, false, false)
        N.SET_MODEL_AS_NO_LONGER_NEEDED(q.model)
        if q.horde then q.horde.pending = q.horde.pending - 1 end
        table.remove(queue, i)
        granted = granted + 1
        if ped ~= 0 then
          N.SET_ENTITY_AS_MISSION_ENTITY(ped, true, true)
          local zr = new_zombie(ped, q.runner and "runner" or "walker", q.x, q.y, q.z, false)
          if q.horde then
            zr.horde = q.horde
            q.horde.members[zr] = true
            zr.march = q.horde.dest
          end
        end
      else
        i = i + 1
      end
    end
  end
end

apply_clipset_to_all = function()
  for _, zr in ipairs(zombies) do
    if alive(zr.ped) then
      N.SET_PED_MOVEMENT_CLIPSET(zr.ped, clipset, 0.25)
      if has("SET_PED_STRAFE_CLIPSET") then N.SET_PED_STRAFE_CLIPSET(zr.ped, clipset) end
    end
  end
end

local function count_ambient()
  local n = 0
  for _, zr in ipairs(zombies) do if not zr.horde then n = n + 1 end end
  return n + #queue
end

local function try_ambient_spawn(now, px, py, pz)
  if now < next_spawn then return end
  next_spawn = now + settings.spawn_interval_ms
  for _ = 1, math.random(2, 4) do
    if count_ambient() >= settings.target_count or #zombies + #queue >= settings.max_zombies then return end
    local x, y, z = find_safe_position(px, py, pz, settings.min_spawn_distance, settings.spawn_radius)
    if x then
      local runner = settings.night_runners and is_night() and math.random() < settings.night_runner_chance
      enqueue(x, y, z, runner, nil)
    end
  end
end

-- One zombie a few metres in front of the player (menu action; also used by the test).
local function spawn_nearby()
  local pl = me()
  local x, y, z = Nv.GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(pl, 0.0, 8.0, 0.0)
  local out = native.ref()
  do local sx, sy, sz = safe_coord(x, y, z) if sx then x, y, z = sx, sy, sz end end
  enqueue(x, y, z, false, nil)
end

--- infection: nearby ambient peds become zombies (added for this port) -------------------------

local function convert(p)
  if p == 0 or by_ped[p] or not alive(p) then return false end
  if p == me() or Nb.IS_PED_A_PLAYER(p) or not Nb.IS_PED_HUMAN(p) then return false end
  if Nb.IS_ENTITY_A_MISSION_ENTITY(p) or Nb.IS_PED_IN_ANY_VEHICLE(p, false) or Nb.IS_PED_IN_GROUP(p) then return false end
  N.SET_ENTITY_AS_MISSION_ENTITY(p, true, true)
  N.CLEAR_PED_TASKS(p)
  local x, y, z = pos(p)
  local runner = settings.night_runners and is_night() and math.random() < settings.night_runner_chance
  new_zombie(p, runner and "runner" or "walker", x, y, z, true)
  return true
end

local function infect(now, px, py, pz)
  if now < next_infect then return end
  next_infect = now + settings.infect_interval_ms
  local r = settings.infect_radius
  for _ = 1, 4 do
    if #zombies >= settings.max_zombies then return end
    local a, d = math.random() * math.pi * 2, math.random() * r * 0.6
    local p = N.GET_RANDOM_PED_AT_COORD(px + math.cos(a) * d, py + math.sin(a) * d, pz, r * 0.5, r * 0.5, 15.0, -1)
    convert(p)
  end
  local out = native.ref()
  if #zombies < settings.max_zombies and Nb.GET_CLOSEST_PED(px, py, pz, r, true, true, out, false, true, -1) then
    convert(out:int())
  end
end

--- hordes (GTAZ HordeSystem, simplified: the horde marches on the player) -------------------

local function horde_center(h)
  local n, sx, sy, sz = 0, 0, 0, 0
  for zr in pairs(h.members) do
    if alive(zr.ped) then
      local x, y, z = pos(zr.ped)
      sx, sy, sz, n = sx + x, sy + y, sz + z, n + 1
    end
  end
  if n == 0 then return h.sx, h.sy, h.sz end
  return sx / n, sy / n, sz / n
end

-- Where a horde starts. At 100-180 m the navmesh/collision is often not streamed in, so
-- GET_SAFE_COORD_FOR_PED fails there: try closer rings, then a road node (the path data covers a
-- much larger area), then the plain point at the player's height.
local function horde_spawn_point(px, py, pz)
  local lo, hi = settings.horde_spawn_min, settings.horde_spawn_max
  for _ = 1, 4 do
    local x, y, z = find_safe_position(px, py, pz, lo, hi)
    if x then return x, y, z, "navmesh" end
    lo, hi = math.max(30.0, lo * 0.6), math.max(50.0, hi * 0.6)
  end
  for _ = 1, 4 do
    local a = math.random() * math.pi * 2
    local d = settings.horde_spawn_min + math.random() * (settings.horde_spawn_max - settings.horde_spawn_min)
    local out = native.ref()
    if Nb.GET_CLOSEST_VEHICLE_NODE(px + math.cos(a) * d, py + math.sin(a) * d, pz, out, 1, 3.0, 0.0) then
      local x, y, z = out:vec()
      local d2 = dist2(x, y, px, py)
      if d2 > 30.0 and d2 < 400.0 then return x, y, z, "road node" end  -- (nodes can be far off)
    end
  end
  local a = math.random() * math.pi * 2
  return px + math.cos(a) * 60.0, py + math.sin(a) * 60.0, pz, "fallback"
end

local function start_horde(night)
  local pl = me()
  local px, py, pz = pos(pl)
  local x, y, z, how = horde_spawn_point(px, py, pz)
  shared.horde_note = how
  log(string.format("horde (%s) at %.0f %.0f %.0f, %.0f m away", how, x, y, z, dist2(x, y, px, py)))
  local h = {members = {}, pending = 0, sx = x, sy = y, sz = z, dest = {px, py, pz}, next_push = game.time() + 5000,
             night = night, t = game.time()}
  local size = night and settings.horde_night_size or settings.horde_size
  for _ = 1, size do
    local a, d = math.random() * math.pi * 2, math.random() * 6.0
    local out = native.ref()
    local hx, hy, hz = x + math.cos(a) * d, y + math.sin(a) * d, z
    do local sx, sy, sz = safe_coord(hx, hy, hz) if sx then hx, hy, hz = sx, sy, sz end end
    enqueue(hx, hy, hz, math.random() < settings.horde_runner_chance, h)
  end
  h.blip = N.ADD_BLIP_FOR_COORD(x, y, z)
  N.SET_BLIP_COLOUR(h.blip, 1)
  N.SET_BLIP_SCALE(h.blip, 1.2)
  blip_name(h.blip, "Horde")
  hordes[#hordes + 1] = h
  S.UI.Notify(night and "~r~A night horde is coming!" or "~r~A zombie horde is on the move!")
  return true
end

local function update_hordes(now, px, py, pz)
  for i = #hordes, 1, -1 do
    local h = hordes[i]
    local n = 0
    for zr in pairs(h.members) do
      if alive(zr.ped) then n = n + 1 end
    end
    local cx, cy, cz = horde_center(h)
    if n == 0 and h.pending <= 0 then
      remove_blip(h.blip)
      if now - h.t > 5000 then
        stats.hordes_cleared = stats.hordes_cleared + 1
        S.UI.Notify("~g~Horde cleared.")
      end
      table.remove(hordes, i)
    elseif n > 0 and dist2(cx, cy, px, py) > settings.horde_despawn then
      for zr in pairs(h.members) do zr.horde, zr.march = nil, nil end
      remove_blip(h.blip)
      table.remove(hordes, i)
    else
      if h.blip and Nb.DOES_BLIP_EXIST(h.blip) then N.SET_BLIP_COORDS(h.blip, cx, cy, cz) end
      h.alive = n
      if now >= h.next_push then
        h.next_push = now + 5000
        h.dest = {px, py, pz}
        for zr in pairs(h.members) do zr.march = h.dest end
      end
    end
  end
end

local function schedule_hordes(now)
  if not settings.hordes then return end
  if next_horde == 0 then next_horde = now + settings.horde_interval_min * 60000 end
  if #hordes == 0 and now >= next_horde then
    start_horde(false)
    next_horde = now + math.floor(settings.horde_interval_min * 60000 * (0.7 + math.random() * 0.6))
  end
  local night = is_night()
  if night and not was_night then
    night_fired = math.random() >= settings.horde_night_chance  -- true = no night horde tonight
  end
  was_night = night
  if night and not night_fired and #hordes == 0 then
    night_fired = true
    start_horde(true)
  end
end

--- world (GTAZ WorldSystem / GameplaySettings) ---------------------------------------------

local world_set = false
local function world_tick()
  if settings.no_traffic then
    N.SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
    N.SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
    N.SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
  end
  if settings.no_ambient_peds then
    N.SET_PED_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
    N.SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME(0.0, 0.0)
  end
  if settings.no_cops then
    if not world_set then
      N.SET_MAX_WANTED_LEVEL(0)
      N.SET_CREATE_RANDOM_COPS(false)
      N.SET_DISPATCH_COPS_FOR_PLAYER(player(), false)
      world_set = true
    end
    if N.GET_PLAYER_WANTED_LEVEL(player()) > 0 then N.CLEAR_PLAYER_WANTED_LEVEL(player()) end
  elseif world_set then
    N.SET_MAX_WANTED_LEVEL(5)
    N.SET_CREATE_RANDOM_COPS(true)
    N.SET_DISPATCH_COPS_FOR_PLAYER(player(), true)
    world_set = false
  end
  if settings.disable_character_switch then
    for _, c in ipairs({19, 166, 167, 168, 169}) do N.DISABLE_CONTROL_ACTION(2, c, true) end
  end
  if settings.disable_phone and not Menu.IsOpen() then N.DISABLE_CONTROL_ACTION(2, 27, true) end
end

local function reset_world()
  if world_set then
    N.SET_MAX_WANTED_LEVEL(5)
    N.SET_CREATE_RANDOM_COPS(true)
    N.SET_DISPATCH_COPS_FOR_PLAYER(player(), true)
    world_set = false
  end
end

--- mode on/off -------------------------------------------------------------------------------

local function clear_all(kill)
  for i = #zombies, 1, -1 do
    local zr = zombies[i]
    if kill then
      if alive(zr.ped) then N.APPLY_DAMAGE_TO_PED(zr.ped, 1000, true) end
    else
      remove_blip(zr.blip)
      if alive(zr.ped) then delete(zr.ped) else release(zr.ped) end
      by_ped[zr.ped] = nil
      zombies[i] = nil
    end
  end
  if not kill then
    for _, h in ipairs(hordes) do remove_blip(h.blip) end
    hordes, queue = {}, {}
  end
end

local function set_enabled(on)
  if on == enabled then return end
  enabled = on
  shared.enabled = on
  if on then
    setup_relationships()
    stats.kills, stats.run_start = 0, game.time()
    next_spawn, next_infect, next_horde = 0, 0, 0
    was_night, night_fired = is_night(), true
    S.UI.Notify("~r~Zombie apocalypse~s~ started. Stay alive.")
  else
    clear_all(false)
    reset_world()
    S.UI.Notify("Zombie apocalypse stopped.")
  end
end

--- HUD ---------------------------------------------------------------------------------------

local function mmss(ms)
  local s = math.floor(ms / 1000)
  return string.format("%02d:%02d", s // 60, s % 60)
end

local function draw_hud(now)
  local x, y, w = 0.915, 0.035, 0.15
  local lines = {
    {"KILLS", tostring(stats.kills)},
    {"ALIVE", mmss(now - stats.run_start)},
    {"ZOMBIES", tostring(#zombies)},
  }
  local h_alive = 0
  for _, h in ipairs(hordes) do h_alive = h_alive + (h.alive or 0) + math.max(h.pending, 0) end
  if #hordes > 0 then lines[#lines + 1] = {"HORDE", tostring(h_alive)} end
  local lh = 0.028
  S.UI.DrawRect(x, y + (lh * #lines + 0.032) / 2, w, lh * #lines + 0.032, 0, 0, 0, 140)
  S.UI.DrawText("ZOMBIES", x - w / 2 + 0.006, y + 0.002, 0.42, 200, 30, 30, 255, 1)
  for i, l in ipairs(lines) do
    local ly = y + 0.028 + (i - 1) * lh
    S.UI.DrawText(l[1], x - w / 2 + 0.006, ly, 0.3, 200, 200, 200, 255, 0)
    N.SET_TEXT_FONT(0)
    N.SET_TEXT_SCALE(0.0, 0.3)
    N.SET_TEXT_COLOUR(255, 255, 255, 255)
    N.SET_TEXT_WRAP(0.0, x + w / 2 - 0.006)
    N.SET_TEXT_RIGHT_JUSTIFY(true)
    N.BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING")
    N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(l[2])
    N.END_TEXT_COMMAND_DISPLAY_TEXT(0.0, ly)
  end
end

--- menu --------------------------------------------------------------------------------------

local function numbers(from, to, step)
  local t = {}
  for v = from, to, step do t[#t + 1] = v end
  return t
end
local function index_of(t, v)
  for i, x in ipairs(t) do if x == v then return i end end
  return 1
end
local function setting_list(m, label, key, values)
  m:List(label, values, index_of(values, settings[key]), function(v) settings[key] = v end)
end
local function setting_toggle(m, label, key, fn)
  m:Toggle(label, settings[key], function(on) settings[key] = on if fn then fn(on) end end)
end

local main = Menu.new("GTAZ Zombies", "ZOMBIE APOCALYPSE")
local mode_item = main:Toggle("Zombie mode", false, function(on) set_enabled(on) end)
main:Action("Spawn zombie nearby", function()
  if not enabled then S.UI.Notify("Turn zombie mode on first.") return end
  spawn_nearby()
end)
main:Action("Start horde now", function()
  if not enabled then S.UI.Notify("Turn zombie mode on first.") return end
  start_horde(false)
end)
main:Action("Kill all zombies", function() clear_all(true) end)
main:Action("Remove all zombies", function() clear_all(false) end)

local zm = Menu.new("GTAZ Zombies", "ZOMBIES")
setting_list(zm, "Ambient zombies", "target_count", numbers(0, 60, 5))
setting_list(zm, "Max zombies", "max_zombies", numbers(10, 80, 5))
setting_list(zm, "Zombie damage", "zombie_damage", numbers(5, 50, 5))
setting_list(zm, "Zombie health", "zombie_health", numbers(150, 500, 50))
setting_toggle(zm, "Night runners", "night_runners")
setting_toggle(zm, "Infect nearby peds", "infect_peds")
setting_toggle(zm, "Zombies attack peds", "attack_peds")
setting_toggle(zm, "Zombie blips", "show_blips")
setting_toggle(zm, "Zombie sounds", "sounds")
main:Submenu("Zombies", zm)

local hm = Menu.new("GTAZ Zombies", "HORDES")
setting_toggle(hm, "Horde events", "hordes", function() next_horde = 0 end)
setting_list(hm, "Every (minutes)", "horde_interval_min", {3, 5, 10, 15, 20, 30})
setting_list(hm, "Horde size", "horde_size", numbers(5, 40, 5))
setting_list(hm, "Night horde size", "horde_night_size", numbers(5, 40, 5))
main:Submenu("Hordes", hm)

local wm = Menu.new("GTAZ Zombies", "WORLD")
setting_toggle(wm, "No cops", "no_cops")
setting_toggle(wm, "No traffic", "no_traffic")
setting_toggle(wm, "No pedestrians", "no_ambient_peds")
setting_toggle(wm, "Disable phone", "disable_phone")
setting_toggle(wm, "Disable character switch", "disable_character_switch")
setting_toggle(wm, "Survival HUD", "hud")
setting_toggle(wm, "Touch button (Z)", "touch_button")
main:Submenu("World & HUD", wm)

--- main loop --------------------------------------------------------------------------------

local player_dead = false

local function zombie_tick()
  local now = game.time()
  frame = frame + 1
  local pl = me()
  if not Nb.DOES_ENTITY_EXIST(pl) then return end
  world_tick()
  assets_tick(now)
  if Nb.IS_ENTITY_DEAD(pl) then
    if not player_dead then
      player_dead = true
      stats.deaths = stats.deaths + 1
      local t = now - stats.run_start
      if t > stats.best_time then stats.best_time = t end
      S.UI.Notify(string.format("~r~You died.~s~ Survived %s with %d kills (best %d).", mmss(t), stats.kills, stats.best_kills))
    end
    return
  end
  if player_dead then
    player_dead = false
    stats.kills, stats.run_start = 0, now
  end
  if not Nb.IS_PLAYER_CONTROL_ON(player()) then return end
  local px, py, pz = pos(pl)
  for i = #zombies, 1, -1 do
    local zr = zombies[i]
    local ok, res = pcall(update_zombie, zr, now, px, py, pz)
    if not ok then report(res) res = nil end
    if res == "dead" then
      try(on_death, zr)
      forget(i)
    elseif res == "gone" then
      forget(i)
    elseif not zr.horde then
      local x, y = pos(zr.ped)
      if dist2(x, y, px, py) > settings.despawn_radius then
        remove_blip(zr.blip)
        zr.blip = nil
        delete(zr.ped)
        forget(i)
      end
    end
  end
  process_queue(now)
  local horde_pending = false
  for _, h in ipairs(hordes) do if h.pending > 0 then horde_pending = true end end
  if not horde_pending then
    if settings.infect_peds then infect(now, px, py, pz) end
    try_ambient_spawn(now, px, py, pz)
  end
  update_hordes(now, px, py, pz)
  schedule_hordes(now)
end

function tick()
  if enabled then try(zombie_tick) end
  if enabled and settings.hud and not Menu.IsOpen() then try(draw_hud, game.time()) end
  mode_item.value = enabled
  if settings.touch_button then try(touch_button, "Z", settings.touch_x, settings.touch_y, main) end
  try(Menu.Update, settings.menu_key, main)
  shared.count = #zombies
  shared.queue = #queue
  shared.hordes = #hordes
  local hm, ha = 0, 0
  for _, h in ipairs(hordes) do
    hm = hm + (h.alive or 0) + math.max(h.pending, 0)
    ha = ha + (h.alive or 0)
  end
  shared.horde_members, shared.horde_alive = hm, ha
end

-- Test hooks (zombies_test.lua): the same things the menu does.
shared.set_enabled = function(on) set_enabled(on) end
shared.spawn_nearby = spawn_nearby
shared.settings = settings
shared.enabled = enabled
shared.menu = main

log("GTAZ zombies loaded: " .. settings.menu_key .. " opens the menu")
