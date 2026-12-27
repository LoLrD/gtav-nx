-- events.lua: game events for mods, and messages between mods.
--
--   local events = require("events")
--   events.on("vehicle_entered", function(veh) log("in", veh) end)
--   events.on("wanted_changed", function(now, before) ... end)
--   events.on("mymod:ready", function(x) ... end)     -- a message another mod emits
--   events.emit("mymod:ready", 42)                     -- calls every handler (in every mod) now
--
-- The library is shared by every mod (require returns the same table), so emit() reaches handlers
-- in other mods. The built-in events below are checked once per game frame by the host (the
-- library's __frame hook), so nothing has to be called from tick(). A handler that raises an error
-- is logged and removed; a mod's handlers are removed when it stops or reloads.
--
-- Built-in events (arguments):
--   player_died ()                         the player's ped died
--   player_respawned (ped)                 alive again (hospital, Busted, mission restart)
--   character_switched (ped, model, before) Michael / Franklin / Trevor switch (new ped and model hash)
--   vehicle_entered (veh, seat)            the player got into a vehicle (seat: -1 = driver)
--   vehicle_exited (veh)                   ... and out of it
--   wanted_changed (level, before)         wanted stars changed
--   weapon_changed (hash, before)          the selected weapon changed
--   ped_spawned (ped), vehicle_spawned (veh)   a new ped / vehicle in the world (checked every 10
--                                          frames, and only while something listens to them)
--   frame ()                               every game frame, before the mods run

local M = {}
local handlers = {}  -- event name -> list of {fn = f, owner = mod id}
local state = {}

local function owner() return script_name and script_name() or "?" end

-- events.on(name, fn): returns a handle for events.off.
function M.on(name, fn)
  assert(type(name) == "string" and type(fn) == "function", "events.on(name, function)")
  local list = handlers[name]
  if not list then list = {} handlers[name] = list end
  local h = {fn = fn, owner = owner(), name = name}
  list[#list + 1] = h
  return h
end

-- events.once(name, fn): like on, removed after the first call.
function M.once(name, fn)
  local h
  h = M.on(name, function(...)
    M.off(h)
    return fn(...)
  end)
  return h
end

function M.off(h)
  local list = h and handlers[h.name]
  if not list then return end
  for i = #list, 1, -1 do
    if list[i] == h then table.remove(list, i) end
  end
end

-- Number of handlers for an event (any mod).
function M.count(name)
  return handlers[name] and #handlers[name] or 0
end

function M.emit(name, ...)
  local list = handlers[name]
  if not list or #list == 0 then return 0 end
  local snapshot = {table.unpack(list)}
  for _, h in ipairs(snapshot) do
    local ok, err = pcall(h.fn, ...)
    if not ok then
      log(string.format("events: a %s handler of %s failed and was removed: %s", name, h.owner, tostring(err)))
      M.off(h)
    end
  end
  return #snapshot
end

--- the built-in events -----------------------------------------------------------------------------

local function check_player()
  local ped = N.PLAYER_PED_ID()
  local dead = Nb.IS_ENTITY_DEAD(ped)
  local model = N.GET_ENTITY_MODEL(ped)
  if state.ped == nil then
    state.ped, state.dead, state.model = ped, dead, model
  end
  if model ~= state.model then
    local before = state.model
    state.model = model
    M.emit("character_switched", ped, model, before)
  end
  if dead ~= state.dead then
    state.dead = dead
    if dead then M.emit("player_died") else M.emit("player_respawned", ped) end
  end
  state.ped = ped

  local veh = 0
  if Nb.IS_PED_IN_ANY_VEHICLE(ped, false) then veh = N.GET_VEHICLE_PED_IS_IN(ped, false) end
  if state.veh == nil then state.veh = veh end
  if veh ~= state.veh then
    local before = state.veh
    state.veh = veh
    if before ~= 0 then M.emit("vehicle_exited", before) end
    if veh ~= 0 then
      local seat = -2
      for s = -1, 6 do
        if N.GET_PED_IN_VEHICLE_SEAT(veh, s) == ped then seat = s break end
      end
      M.emit("vehicle_entered", veh, seat)
    end
  end

  local wanted = N.GET_PLAYER_WANTED_LEVEL(N.PLAYER_ID())
  if state.wanted == nil then state.wanted = wanted end
  if wanted ~= state.wanted then
    local before = state.wanted
    state.wanted = wanted
    M.emit("wanted_changed", wanted, before)
  end

  local weapon = N.GET_SELECTED_PED_WEAPON(ped)
  if state.weapon == nil then state.weapon = weapon end
  if weapon ~= state.weapon then
    local before = state.weapon
    state.weapon = weapon
    M.emit("weapon_changed", weapon, before)
  end
end

-- New handles in a pool since the last look (the first look only remembers).
local function diff(kind, list, event)
  local seen = state[kind]
  local now = {}
  for _, h in ipairs(list) do now[h] = true end
  if seen then
    for _, h in ipairs(list) do
      if not seen[h] then M.emit(event, h) end
    end
  end
  state[kind] = now
end

local frame_no = 0
local function player_events_wanted()
  for _, name in ipairs({"player_died", "player_respawned", "character_switched", "vehicle_entered",
                         "vehicle_exited", "wanted_changed", "weapon_changed"}) do
    if M.count(name) > 0 then return true end
  end
  return false
end

-- Host hooks (lua_host.cpp): once a frame before the mods run, and when a mod stops.
function M.__frame()
  frame_no = frame_no + 1
  M.emit("frame")
  if player_events_wanted() then check_player() else state.ped = nil state.veh = nil state.wanted = nil state.weapon = nil end
  if frame_no % 10 == 0 then
    if M.count("ped_spawned") > 0 then diff("peds", world.peds(), "ped_spawned") else state.peds = nil end
    if M.count("vehicle_spawned") > 0 then diff("vehicles", world.vehicles(), "vehicle_spawned") else state.vehicles = nil end
  end
end

function M.__script_unloaded(id)
  for _, list in pairs(handlers) do
    for i = #list, 1, -1 do
      if list[i].owner == id then table.remove(list, i) end
    end
  end
end

return M
