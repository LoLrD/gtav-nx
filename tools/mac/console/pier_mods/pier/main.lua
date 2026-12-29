local X, Y, Z = -1670.7, -1125.0, 13.0
local COP, CAR = joaat("S_M_Y_COP_01"), joaat("POLICE")
local PISTOL, CARBINE, RPG = joaat("WEAPON_PISTOL"), joaat("WEAPON_CARBINERIFLE"), joaat("WEAPON_RPG")
local FULL_AUTO = joaat("FIRING_PATTERN_FULL_AUTO")
local ROCKET = 4
local FIRST_ARMOUR, CLEAR_ARMOUR, REPORT_MS, BODY_MS, WRECK_MS = 101, 10, 10000, 4000, 20000
local CLEAR_METRES = 300.0
local STEP_METRES, WALK_MS, TURN_DEGREES, RUN = 6.0, 1800, 200.0, 2.0

local SCENES = {
  {name = "base", cops = 0, cars = 0},
  {name = "smoke", cops = 0, cars = 0, blast_ms = 2500},
  {name = "wrecks", cops = 0, cars = 6, burning = true},
  {name = "bazooka", cops = 10, cars = 5, weapon = RPG, aim_ms = 2500},
  {name = "rifle", cops = 10, cars = 5, weapon = CARBINE, aim_ms = 1000},
  {name = "hunt_bazooka", cops = 10, cars = 5, weapon = RPG, shoot_ms = 1600, walks = true, body_ms = 15000},
  {name = "hunt_rifle", cops = 10, cars = 5, weapon = CARBINE, shoot_ms = 3000, walks = true, body_ms = 15000},
}

local scene, cops, cars, bodies, no_particles = nil, {}, {}, {}, false
local ordered, reported, blasted, blasts, killed = 0, 0, 0, 0, 0
local target, seen, until_ms, walking, side, facing = nil, 0, 0, true, 1, 0.0

local function hero() return N.PLAYER_PED_ID() end

local function ring(i, count, near, far)
  local angle = math.rad(360.0 * (i - 0.5) / count)
  local away = near + (far - near) * ((i * 7) % count) / math.max(count - 1, 1)
  return X + math.sin(angle) * away, Y + math.cos(angle) * away, (180.0 - math.deg(angle)) % 360.0
end

local function ground(x, y)
  local z = native.ref()
  return Nb.GET_GROUND_Z_FOR_3D_COORD(x, y, Z + 4.0, z) and z:float() + 1.0 or Z
end

local function gone(place)
  if place.id and Nb.DOES_ENTITY_EXIST(place.id) then
    if place.car then N.DELETE_VEHICLE(native.ref(place.id)) else N.DELETE_PED(native.ref(place.id)) end
  end
  place.id, place.dead = nil, nil
end

local function clear()
  for _, list in ipairs({cops, cars, bodies}) do for _, place in ipairs(list) do gone(place) end end
  cops, cars, bodies = {}, {}, {}
end

local function stand(place)
  local ped = N.CREATE_PED(6, COP, place.x, place.y, ground(place.x, place.y), place.heading, false, false)
  if ped == 0 then return end
  place.id = ped
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 46, true)
  N.SET_PED_FLEE_ATTRIBUTES(ped, 0, false)
  N.GIVE_DELAYED_WEAPON_TO_PED(ped, PISTOL, 9999, true)
  N.SET_CURRENT_PED_WEAPON(ped, PISTOL, true)
  N.TASK_COMBAT_PED(ped, hero(), 0, 16)
  N.SET_PED_KEEP_TASK(ped, true)
end

local function park(place, now)
  local car = N.CREATE_VEHICLE(CAR, place.x, place.y, ground(place.x, place.y), place.heading, false, false)
  if car == 0 then return end
  place.id = car
  if scene.burning then
    place.dead = now
    N.EXPLODE_VEHICLE(car, true, false)
  end
end

local function choose()
  local asked = N.GET_PLAYER_MAX_ARMOUR(N.PLAYER_ID()) - FIRST_ARMOUR
  no_particles = asked >= CLEAR_ARMOUR
  local one = SCENES[asked % CLEAR_ARMOUR + 1]
  if one == scene then return end
  clear()
  scene, blasts, killed, reported, target, facing = one, 0, 0, game.time(), nil, Nf.GET_ENTITY_HEADING(hero())
  if not one then return end
  for i = 1, one.cops do cops[i] = {}; cops[i].x, cops[i].y, cops[i].heading = ring(i, one.cops, 9.0, 26.0) end
  for i = 1, one.cars do cars[i] = {car = true}; cars[i].x, cars[i].y, cars[i].heading = ring(i, one.cars, 12.0, 20.0) end
  log("scene " .. one.name)
end

local function nearest()
  local x, y = Nv.GET_ENTITY_COORDS(hero(), true)
  local best, found = 1.0e9, nil
  for _, place in ipairs(cops) do
    if place.id and not place.dead then
      local px, py = Nv.GET_ENTITY_COORDS(place.id, true)
      local away = (px - x) ^ 2 + (py - y) ^ 2
      if away < best then best, found = away, place.id end
    end
  end
  return found
end

local function arm()
  N.GIVE_DELAYED_WEAPON_TO_PED(hero(), scene.weapon, 9999, true)
  N.SET_CURRENT_PED_WEAPON(hero(), scene.weapon, true)
end

local function shoot()
  local found = nearest()
  if not found then return end
  arm()
  N.TASK_SHOOT_AT_ENTITY(hero(), found, scene.aim_ms + 200, FULL_AUTO)
end

local function look(now)
  local x, y, z = Nv.GET_GAMEPLAY_CAM_COORD()
  local tx, ty, tz = Nv.GET_ENTITY_COORDS(target, true)
  local away = math.sqrt((tx - x) ^ 2 + (ty - y) ^ 2)
  local wanted = -math.deg(math.atan(tx - x, ty - y))
  local turn = (wanted - facing + 180.0) % 360.0 - 180.0
  local most = TURN_DEGREES * math.min(now - seen, 100) / 1000.0
  facing = facing + math.max(-most, math.min(most, turn))
  N.SET_GAMEPLAY_CAM_RELATIVE_HEADING((facing - Nf.GET_ENTITY_HEADING(hero()) + 180.0) % 360.0 - 180.0)
  N.SET_GAMEPLAY_CAM_RELATIVE_PITCH(math.deg(math.atan(tz + 0.2 - z, away)), 1.0)
end

local function hunt(now)
  if not target or not Nb.DOES_ENTITY_EXIST(target) or Nb.IS_ENTITY_DEAD(target) then target = nearest() end
  if target then look(now) end
  seen = now
  if now < until_ms then return end
  walking = not walking or not target
  if walking then
    side, until_ms = -side, now + WALK_MS
    N.TASK_GO_STRAIGHT_TO_COORD(hero(), X + side * STEP_METRES, Y - side * STEP_METRES, Z, RUN, WALK_MS, 0.0, 0.5)
  else
    target, until_ms = nearest() or target, now + scene.shoot_ms
    arm()
    N.TASK_SHOOT_AT_ENTITY(hero(), target, scene.shoot_ms, FULL_AUTO)
  end
end

local function update()
  choose()
  if not scene then return end
  local now = game.time()
  if no_particles then N.REMOVE_PARTICLE_FX_IN_RANGE(X, Y, Z, CLEAR_METRES) end
  for _, place in ipairs(cops) do
    if not place.id then
      stand(place)
    elseif place.dead then
      if now - place.dead > BODY_MS then
        if scene.body_ms then
          bodies[#bodies + 1] = {id = place.id, dead = place.dead}
          place.id, place.dead = nil, nil
        else
          gone(place)
        end
      end
    elseif not Nb.DOES_ENTITY_EXIST(place.id) or Nb.IS_ENTITY_DEAD(place.id) then
      place.dead, killed = now, killed + 1
    end
  end
  if bodies[1] and now - bodies[1].dead > scene.body_ms then gone(table.remove(bodies, 1)) end
  for i, place in ipairs(cars) do
    if place.id and not place.dead and Nb.IS_ENTITY_DEAD(place.id) then place.dead = now end
    if place.dead and now - place.dead > WRECK_MS + 700 * i then gone(place) end
    if not place.id then park(place, now) end
  end
  if scene.blast_ms and now - blasted > scene.blast_ms then
    blasted, blasts = now, blasts + 1
    local x, y = ring(blasts % 9 + 1, 9, 13.0, 24.0)
    N.ADD_EXPLOSION(x, y, ground(x, y), ROCKET, 1.0, true, false, 0.0)
  end
  if scene.walks then
    hunt(now)
  elseif #cops > 0 and now - ordered > scene.aim_ms then
    ordered = now
    shoot()
  end
  if now - reported > REPORT_MS then
    reported = now
    local alive, whole = 0, 0
    for _, place in ipairs(cops) do if place.id and not place.dead then alive = alive + 1 end end
    for _, place in ipairs(cars) do if place.id and not place.dead then whole = whole + 1 end end
    log(string.format("%s%s: %d cops stand, %d cars whole of %d, %d blasts, %d cops killed", scene.name, no_particles and " without particles" or "", alive, whole, #cars, blasts, killed))
  end
end

for _, model in ipairs({COP, CAR}) do
  N.REQUEST_MODEL(model)
  while not Nb.HAS_MODEL_LOADED(model) do wait(0) end
end

function tick() update() end

function on_stop() clear() end
