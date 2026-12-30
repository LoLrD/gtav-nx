local MODELS = {"G_M_Y_FAMCA_01", "G_M_Y_BALLAEAST_01", "A_M_Y_DOWNTOWN_01", "A_M_Y_BUSINESS_01"}
local HATED = joaat("HATES_PLAYER")
local PISTOL, CARBINE, FISTS = joaat("WEAPON_PISTOL"), joaat("WEAPON_CARBINERIFLE"), joaat("WEAPON_UNARMED")
local MARK_SIZE, JUMP, BACK_MS, ORDER_MS, REPORT_MS = 0.6, 0.5, 1500, 1000, 10000

local SCENES = {
  {name = "shooting", x = 195.0, y = -933.0, people = 18, near = 9.0, far = 24.0, spread = 240.0, weapon = PISTOL, hero = CARBINE},
  {name = "melee", x = 197.0, y = -933.0, people = 14, near = 2.5, far = 8.0, spread = 360.0, weapon = FISTS, hero = FISTS},
  {name = "nobody", x = 205.0, y = -933.0, people = 0},
}

local scene, places, ordered, reported, fallen, last_x, last_y = nil, {}, 0, 0, 0, 0.0, 0.0

local function me() return N.PLAYER_PED_ID() end

local function load_models()
  for _, name in ipairs(MODELS) do
    N.REQUEST_MODEL(joaat(name))
    while not Nb.HAS_MODEL_LOADED(joaat(name)) do wait(0) end
  end
end

local function remove(place)
  if place.ped and Nb.DOES_ENTITY_EXIST(place.ped) then N.DELETE_PED(native.ref(place.ped)) end
  place.ped = nil
end

local function clear()
  for _, place in ipairs(places) do remove(place) end
  places = {}
end

local function place_of(i)
  local share = (i - 0.5) / scene.people
  local angle = math.rad((share - 0.5) * scene.spread)
  local far = scene.near + (scene.far - scene.near) * ((i * 7) % scene.people) / math.max(scene.people - 1, 1)
  return {x = scene.x + math.sin(angle) * far, y = scene.y + math.cos(angle) * far, model = joaat(MODELS[i % #MODELS + 1]),
          heading = (180.0 - math.deg(angle)) % 360.0, due = 0}
end

local function stand(place)
  local _, _, z = Nv.GET_ENTITY_COORDS(me(), true)
  local ground = native.ref()
  if Nb.GET_GROUND_Z_FOR_3D_COORD(place.x, place.y, z + 4.0, ground) then z = ground:float() + 1.0 end
  local ped = N.CREATE_PED(4, place.model, place.x, place.y, z, place.heading, false, false)
  if ped == 0 then return end
  place.ped = ped
  N.SET_PED_RELATIONSHIP_GROUP_HASH(ped, HATED)
  N.SET_PED_COMBAT_ATTRIBUTES(ped, 46, true)
  N.SET_PED_FLEE_ATTRIBUTES(ped, 0, false)
  N.SET_PED_ACCURACY(ped, 20)
  N.REMOVE_ALL_PED_WEAPONS(ped, true)
  if scene.weapon ~= FISTS then
    N.GIVE_DELAYED_WEAPON_TO_PED(ped, scene.weapon, 9999, true)
    N.SET_CURRENT_PED_WEAPON(ped, scene.weapon, true)
  end
  N.TASK_COMBAT_PED(ped, me(), 0, 16)
  N.SET_PED_KEEP_TASK(ped, true)
end

local function order_hero()
  local hero, best, target = me(), 1.0e9, nil
  local x, y = Nv.GET_ENTITY_COORDS(hero, true)
  for _, place in ipairs(places) do
    if place.ped and Nb.DOES_ENTITY_EXIST(place.ped) and not Nb.IS_ENTITY_DEAD(place.ped) then
      local px, py = Nv.GET_ENTITY_COORDS(place.ped, true)
      local away = (px - x) ^ 2 + (py - y) ^ 2
      if away < best then best, target = away, place.ped end
    end
  end
  if not target then return end
  N.SET_CURRENT_PED_WEAPON(hero, scene.hero, true)
  if scene.hero == FISTS then
    if not Nb.IS_PED_IN_MELEE_COMBAT(hero) then N.TASK_COMBAT_PED(hero, target, 0, 16) end
  else
    N.TASK_SHOOT_AT_ENTITY(hero, target, ORDER_MS + 200, joaat("FIRING_PATTERN_FULL_AUTO"))
  end
end

local function choose()
  local x, y = Nv.GET_ENTITY_COORDS(me(), true)
  local jumped = math.abs(x - last_x) + math.abs(y - last_y) > JUMP
  last_x, last_y = x, y
  if not jumped then return end
  for _, one in ipairs(SCENES) do
    if one ~= scene and math.abs(x - one.x) < MARK_SIZE and math.abs(y - one.y) < MARK_SIZE then
      clear()
      scene, fallen, reported = one, 0, game.time()
      for i = 1, scene.people do places[i] = place_of(i) end
      log("scene " .. scene.name)
      return
    end
  end
end

local function update()
  choose()
  if not scene then return end
  local now = game.time()
  for _, place in ipairs(places) do
    if not place.ped then
      if now >= place.due then stand(place) end
    elseif not Nb.DOES_ENTITY_EXIST(place.ped) or Nb.IS_ENTITY_DEAD(place.ped) then
      if not place.down then
        place.down, fallen = now, fallen + 1
      elseif now - place.down > BACK_MS then
        remove(place)
        place.down, place.due = nil, now
      end
    end
  end
  if #places > 0 and now - ordered > ORDER_MS then
    ordered = now
    order_hero()
  end
  if now - reported > REPORT_MS then
    reported = now
    local alive = 0
    for _, place in ipairs(places) do if place.ped and not place.down then alive = alive + 1 end end
    log(string.format("%s: %d stand, %d fell since the start", scene.name, alive, fallen))
  end
end

load_models()

function tick() update() end

function on_stop() clear() end
