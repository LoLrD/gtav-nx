local SULTAN, OTHER, BOX = joaat("SULTAN"), joaat("PREMIER"), joaat("PROP_CONTAINER_01A")
local PEOPLE = {joaat("A_M_Y_BUSINESS_01"), joaat("A_F_Y_BUSINESS_01"), joaat("A_M_Y_DOWNTOWN_01")}
local PEOPLE_IN_CAR, PEOPLE_NEAR = 2, 4
local POLES = {
  joaat("PROP_TRAFFIC_01A"), joaat("PROP_TRAFFIC_01B"), joaat("PROP_TRAFFIC_01D"), joaat("PROP_TRAFFIC_03A"),
  joaat("PROP_STREETLIGHT_01"), joaat("PROP_STREETLIGHT_01B"), joaat("PROP_STREETLIGHT_03"), joaat("PROP_STREETLIGHT_03B"),
}
local STREETS = {{300.0, 180.0, 104.0}, {229.5, -980.5, 29.5}, {-540.0, -210.0, 37.0}, {-639.3, -971.4, 20.8}, {-200.0, -542.0, 35.1}}
local NEAR_METRES, LEVEL_METRES = 14.0, 1.5
local AWAY = {1500.0, 3200.0, 41.0}
local FIRST_ARMOUR = 111
local SPEED, RUN_METRES, SIDE_METRES, TOUCH_METRES, AFTER_MS, AWAY_MS, BACK_MS = 21.0, 50.0, 35.0, 5.0, 6000, 5000, 7000
local KINDS = {"pole", "people", "empty", "box"}

local kind, step, since, car, target, other, street, pole, start, heading, hits = nil, "idle", 0, nil, nil, nil, 1, nil, nil, 0.0, 0
local people = {}

local function hero() return N.PLAYER_PED_ID() end

local function ground(x, y, z)
  local found = native.ref()
  return Nb.GET_GROUND_Z_FOR_3D_COORD(x, y, z + 4.0, found) and found:float() or z
end

local function toward(ax, ay, bx, by) return -math.deg(math.atan(bx - ax, by - ay)) % 360.0 end

local function road(x, y, z)
  local out, turned = native.ref(), native.ref()
  if not Nb.GET_CLOSEST_VEHICLE_NODE_WITH_HEADING(x, y, z, out, turned, 1, 3.0, 0) then return nil end
  local rx, ry, rz = out:vec()
  return {x = rx, y = ry, z = rz, heading = turned:float()}
end

local function back_along(place, metres)
  local along = math.rad(place.heading)
  local x, y = place.x + math.sin(along) * metres, place.y - math.cos(along) * metres
  return x, y, ground(x, y, place.z)
end

local function open_road(place)
  for metres = 10.0, RUN_METRES, 10.0 do
    local x, y, z = back_along(place, metres)
    local near = road(x, y, z)
    if not near or (near.x - x) ^ 2 + (near.y - y) ^ 2 > NEAR_METRES ^ 2 or math.abs(z - place.z) > metres * 0.1 + LEVEL_METRES then return false end
  end
  return true
end

local function find_pole()
  local x, y, z = table.unpack(STREETS[street])
  local best, away = nil, 1.0e9
  for _, model in ipairs(POLES) do
    local id = N.GET_CLOSEST_OBJECT_OF_TYPE(x, y, z, 80.0, model, false)
    if id ~= 0 then
      local px, py, pz = Nv.GET_ENTITY_COORDS(id, true)
      local d, node = (px - x) ^ 2 + (py - y) ^ 2, road(px, py, pz)
      if d < away and node and (node.x - px) ^ 2 + (node.y - py) ^ 2 < NEAR_METRES ^ 2 and math.abs(node.z - pz) < LEVEL_METRES and open_road(node) then
        best, away = {x = px, y = py, z = pz, model = model, road = node}, d
      end
    end
  end
  return best
end

local function drop(id, is_car)
  if id and Nb.DOES_ENTITY_EXIST(id) then
    if is_car then N.DELETE_VEHICLE(native.ref(id)) else N.DELETE_OBJECT(native.ref(id)) end
  end
end

local function clear()
  for _, id in ipairs(people) do
    if Nb.DOES_ENTITY_EXIST(id) then N.DELETE_PED(native.ref(id)) end
  end
  people = {}
  drop(car, true)
  drop(other, kind ~= "box")
  car, other = nil, nil
end

local function go(name, now) step, since = name, now end

local function leave(now)
  clear()
  N.SET_ENTITY_COORDS(hero(), AWAY[1], AWAY[2], AWAY[3], false, false, false, true)
  go("away", now)
end

local function come_back(now)
  local x, y, z = table.unpack(STREETS[street])
  N.SET_ENTITY_COORDS(hero(), x, y, z, false, false, false, true)
  go("back", now)
end

local function line_up(now)
  pole = find_pole()
  if not pole then
    log("no pole by an open road near street " .. street)
    street = street % #STREETS + 1
    leave(now)
    return
  end
  local along = math.rad(pole.road.heading)
  local sx, sy, sz = back_along(pole.road, RUN_METRES)
  start = {x = sx, y = sy, z = sz}
  target = {x = pole.x, y = pole.y, z = pole.z}
  if kind ~= "pole" then
    local tx, ty, tz = back_along(pole.road, RUN_METRES - SIDE_METRES)
    target = {x = tx, y = ty, z = tz}
  end
  heading = toward(start.x, start.y, target.x, target.y)
  N.CLEAR_AREA_OF_VEHICLES(pole.x, pole.y, pole.z, 70.0, false, false, false, false, false)
  if kind == "people" or kind == "empty" then
    other = N.CREATE_VEHICLE(OTHER, target.x, target.y, target.z + 0.5, (heading + 90.0) % 360.0, false, false)
  elseif kind == "box" then
    other = N.CREATE_OBJECT(BOX, target.x, target.y, target.z, false, false, false)
    N.FREEZE_ENTITY_POSITION(other, true)
  end
  if kind == "people" then
    for i = 1, PEOPLE_IN_CAR do people[i] = N.CREATE_PED_INSIDE_VEHICLE(other, 4, PEOPLE[i], i - 2, false, false) end
    for i = 1, PEOPLE_NEAR do
      local x = target.x + math.cos(along) * (i % 2 == 0 and 7.0 or -7.0)
      local y = target.y + math.sin(along) * (i % 2 == 0 and 7.0 or -7.0) + (i > 2 and 3.0 or -3.0)
      people[#people + 1] = N.CREATE_PED(4, PEOPLE[i % #PEOPLE + 1], x, y, ground(x, y, target.z) + 1.0, 0.0, false, false)
    end
    N.TASK_VEHICLE_DRIVE_WANDER(people[1], other, 0.0, 0)
    for _, id in ipairs(people) do N.SET_PED_AS_NO_LONGER_NEEDED(native.ref(id)) end
  end
  car = N.CREATE_VEHICLE(SULTAN, start.x, start.y, start.z + 0.6, heading, false, false)
  N.SET_PED_INTO_VEHICLE(hero(), car, -1)
  N.SET_VEHICLE_ENGINE_ON(car, true, true)
  N.SET_GAMEPLAY_CAM_RELATIVE_HEADING(0.0)
  go("ready", now)
end

local function drive(now)
  local x, y = Nv.GET_ENTITY_COORDS(car, true)
  local away = math.sqrt((target.x - x) ^ 2 + (target.y - y) ^ 2)
  if away > TOUCH_METRES and now - since < 6000 then
    N.SET_ENTITY_HEADING(car, toward(x, y, target.x, target.y))
    N.SET_VEHICLE_FORWARD_SPEED(car, SPEED)
    return
  end
  hits = hits + 1
  log(string.format("hit %d %s street %d at %.1f %.1f, %.1f m left", hits, kind, street, target.x, target.y, away))
  go("after", now)
end

local function tell()
  local broken = Nb.HAS_CLOSEST_OBJECT_OF_TYPE_BEEN_BROKEN(pole.x, pole.y, pole.z, 3.0, pole.model, 0)
  local x, y = Nv.GET_ENTITY_COORDS(car, true)
  local out = 0
  for i = 1, PEOPLE_IN_CAR do
    if people[i] and Nb.DOES_ENTITY_EXIST(people[i]) and not Nb.IS_PED_IN_ANY_VEHICLE(people[i], false) then out = out + 1 end
  end
  log(string.format("after hit %d: the pole %s, the car %.1f m away at %.1f m/s, %d of the people in the car are out", hits, broken and "is broken" or "stands",
                    math.sqrt((target.x - x) ^ 2 + (target.y - y) ^ 2), Nf.GET_ENTITY_SPEED(car), out))
end

local function update()
  local now = game.time()
  local asked = KINDS[N.GET_PLAYER_MAX_ARMOUR(N.PLAYER_ID()) - FIRST_ARMOUR + 1]
  if asked ~= kind then
    clear()
    kind = asked
    if kind then leave(now) else go("idle", now) end
  end
  if not kind then return end
  N.SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
  N.SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
  N.SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
  N.SET_PED_DENSITY_MULTIPLIER_THIS_FRAME(0.0)
  if step == "away" and now - since > AWAY_MS then come_back(now)
  elseif step == "back" and now - since > BACK_MS then line_up(now)
  elseif step == "ready" and now - since > 1500 then go("drive", now)
  elseif step == "drive" then drive(now)
  elseif step == "after" and now - since > AFTER_MS then
    tell()
    leave(now)
  end
end

for _, model in ipairs({SULTAN, OTHER, BOX, table.unpack(PEOPLE)}) do
  N.REQUEST_MODEL(model)
  while not Nb.HAS_MODEL_LOADED(model) do wait(0) end
end

function tick() update() end

function on_stop() clear() end
