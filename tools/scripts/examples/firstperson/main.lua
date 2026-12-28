-- firstperson: the view from the hero's eyes, on foot and in vehicles, for the port's Lua mods.
--
-- By gtav-nx, GPL-3.0. NOTES.md says how it works and what it leaves to the game's own camera.

local Menu = require("menu")

local M = {}
shared.firstperson = M

--- settings ---------------------------------------------------------------------------------------

local defaults = {on = false, foot = true, vehicle = true, fov = 60, shortcut = 1}
local settings = {}
for name, value in pairs(defaults) do settings[name] = storage.get(name, value) end
M.settings = settings

local SHORTCUTS = {"Back", "Left", false}
local HOLD_MS, TAP_MS = 400, 250

--- words ------------------------------------------------------------------------------------------

local WORDS = {
  en = {title = "First person", view = "View", foot = "On foot", vehicle = "In vehicles", fov = "Field of view",
        shortcut = "Switch by", shortcuts = {"Hold Minus", "Hold D-pad Left", "Menu only"}, on = "On", off = "Off"},
  ru = {title = "От первого лица", view = "Вид", foot = "Пешком", vehicle = "В транспорте", fov = "Угол обзора",
        shortcut = "Включать", shortcuts = {"Держать Минус", "Держать влево", "Только в меню"}, on = "Вкл.", off = "Выкл."},
  zh = {title = "第一人稱", view = "視角", foot = "步行", vehicle = "載具", fov = "視野",
        shortcut = "切換方式", shortcuts = {"長按減號鍵", "長按方向鍵左", "僅選單"}, on = "開", off = "關"},
}
local function words() return WORDS[game.language()] or WORDS.en end

--- when the game keeps its own camera -------------------------------------------------------------

local HEAD = 31086
local TASK_LADDER = 1
local WINDOWLESS = {joaat("rhino")}
local cam, kind, hero, opened_at = nil, nil, 0, 0

local function other_camera()
  if not cam then return not Nb.IS_GAMEPLAY_CAM_RENDERING() end
  local rendering = N.GET_RENDERING_CAM()
  return game.time() - opened_at > 200 and rendering ~= cam and rendering ~= -1
end

-- A script that turned the script cameras off as its own cleanup turned ours off too.
local function put_out() return cam and game.time() - opened_at > 200 and N.GET_RENDERING_CAM() == -1 end

local function windowless(ped)
  if not Nb.IS_PED_IN_ANY_VEHICLE(ped, false) then return false end
  local model = N.GET_ENTITY_MODEL(N.GET_VEHICLE_PED_IS_IN(ped, false)) & 0xFFFFFFFF
  for _, m in ipairs(WINDOWLESS) do if m & 0xFFFFFFFF == model then return true end end
  return false
end

local function parachuting(ped)
  return N.GET_PED_PARACHUTE_STATE(ped) > -1 or Nb.IS_PED_IN_PARACHUTE_FREE_FALL(ped)
end

local REASONS = {
  {"death", function(ped, me) return Nb.IS_ENTITY_DEAD(ped) or Nb.IS_PLAYER_DEAD(me) end},
  {"arrest", function(_, me) return Nb.IS_PLAYER_BEING_ARRESTED(me, true) end},
  {"cutscene", function() return Nb.IS_CUTSCENE_PLAYING() end},
  {"switch", function() return Nb.IS_PLAYER_SWITCH_IN_PROGRESS() end},
  {"loading", function() return Nb.IS_SCREEN_FADED_OUT() end},
  {"scope", function() return Nb.IS_FIRST_PERSON_AIM_CAM_ACTIVE() end},
  {"phone", function(ped) return Nb.IS_PED_RUNNING_MOBILE_PHONE_TASK(ped) end},
  {"no control", function(_, me) return not Nb.IS_PLAYER_CONTROL_ON(me) end},
  {"water", function(ped) return Nb.IS_PED_SWIMMING(ped) end},
  {"parachute", parachuting},
  {"ladder", function(ped) return Nb.GET_IS_TASK_ACTIVE(ped, TASK_LADDER) or Nb.IS_PED_CLIMBING(ped) end},
  {"cover", function(ped) return Nb.IS_PED_IN_COVER(ped, false) end},
  {"fall", function(ped) return Nb.IS_PED_RAGDOLL(ped) end},
  {"no window", windowless},
  {"cinematic", function() return Nb.IS_CINEMATIC_CAM_RENDERING() end},
  {"another camera", other_camera},
}

local function reason(ped, me)
  for _, r in ipairs(REASONS) do
    if r[2](ped, me) then return r[1] end
  end
end

--- the camera -------------------------------------------------------------------------------------

local EYES = {
  foot = {forward = 0.14, reach = 0.12, up = 0.10, near = 0.10},
  vehicle = {forward = 0.12, reach = 0.0, up = 0.09, near = 0.06},
}
M.eyes = EYES

local attached = {0.0, 0.0, 0.0}

-- Another script's camera stays on: only ours goes.
local function close()
  if not cam then return end
  if not other_camera() then N.RENDER_SCRIPT_CAMS(false, false, 0, true, false) end
  N.SET_CAM_ACTIVE(cam, false)
  N.DESTROY_CAM(cam, false)
  cam, kind, hero = nil, nil, 0
end

local function open(new_kind, ped, vehicle)
  if put_out() then close() end
  if kind == new_kind and hero == ped then return end
  local before = cam
  cam, kind, hero, opened_at = N.CREATE_CAM("DEFAULT_SCRIPTED_CAMERA", false), new_kind, ped, game.time()
  attached = {9.0, 9.0, 9.0}
  N.SET_CAM_NEAR_CLIP(cam, EYES[kind].near)
  N.SET_CAM_AFFECTS_AIMING(cam, true)
  N.SET_CAM_CONTROLS_MINI_MAP_HEADING(cam, true)
  if kind == "vehicle" then N.SET_CAM_INHERIT_ROLL_VEHICLE(cam, vehicle) end
  N.SET_CAM_ACTIVE(cam, true)
  if before then
    N.SET_CAM_ACTIVE(before, false)
    N.DESTROY_CAM(before, false)
  else
    N.RENDER_SCRIPT_CAMS(true, false, 0, true, false)
  end
end

local function direction(pitch, yaw)
  local p, y = math.rad(pitch), math.rad(yaw)
  return -math.sin(y) * math.cos(p), math.cos(y) * math.cos(p), math.sin(p)
end

local function between(a, b) return (a - b + 180.0) % 360.0 - 180.0 end

-- The camera hangs on the head bone, moved from its middle to the eyes along the look: the head stays behind it. A look
-- far down or up moves it further, or the face shows from inside.
local TILT_FROM, TILT_TO = 15.0, 55.0
local function hang(ped, yaw, pitch)
  local eyes = EYES[kind]
  local tilt = math.max(0.0, math.min(1.0, (math.abs(pitch) - TILT_FROM) / (TILT_TO - TILT_FROM)))
  local forward = eyes.forward + eyes.reach * tilt
  local x, y = direction(0.0, yaw)
  local dx, dy, dz = x * forward, y * forward, eyes.up
  if math.abs(dx - attached[1]) + math.abs(dy - attached[2]) + math.abs(dz - attached[3]) < 0.01 then return end
  attached = {dx, dy, dz}
  N.ATTACH_CAM_TO_PED_BONE(cam, ped, HEAD, dx, dy, dz, false)
end

--- on foot ----------------------------------------------------------------------------------------

local TURN_FROM, TURN_TO = 45.0, 6.0
local turning = false

local function turn_with_view(ped, yaw, aiming)
  local x, y = pad.stick("left")
  if aiming or x * x + y * y > 0.05 or Nf.GET_ENTITY_SPEED(ped) > 0.5 then turning = false return end
  local off = math.abs(between(yaw, Nf.GET_ENTITY_HEADING(ped)))
  if off > TURN_FROM then turning = true elseif off < TURN_TO then turning = false end
  if turning then N.SET_PED_DESIRED_HEADING(ped, yaw) end
end

local function look_on_foot(ped, aiming)
  local pitch, _, yaw = Nv.GET_GAMEPLAY_CAM_ROT(2)
  open("foot", ped)
  hang(ped, yaw, pitch)
  N.SET_CAM_ROT(cam, pitch, 0.0, yaw, 2)
  turn_with_view(ped, yaw, aiming)
end

--- in vehicles ------------------------------------------------------------------------------------

local LOOK_YAW, LOOK_PITCH, LOOK_SPEED = 130.0, 35.0, 8.0
local side, height, looked_at = 0.0, 0.0, 0

local function look_around()
  local now = game.time()
  local step = 1.0 - math.exp(-LOOK_SPEED * math.min(now - looked_at, 100) / 1000.0)
  looked_at = now
  local x, y = pad.stick("right")
  local want_side, want_height = 0.0, 0.0
  if x * x + y * y > 0.05 then want_side, want_height = -x * LOOK_YAW, y * LOOK_PITCH end
  if pad.down("RS") then want_side, want_height = 180.0, 0.0 end
  side, height = side + (want_side - side) * step, height + (want_height - height) * step
end

local function look_from_seat(ped, vehicle, aiming)
  open("vehicle", ped, vehicle)
  if aiming then
    local pitch, _, yaw = Nv.GET_GAMEPLAY_CAM_ROT(2)
    N.STOP_CAM_POINTING(cam)
    hang(ped, yaw, pitch)
    N.SET_CAM_ROT(cam, pitch, 0.0, yaw, 2)
    side, height = 0.0, 0.0
    return
  end
  look_around()
  hang(ped, Nf.GET_ENTITY_HEADING(vehicle) + side, height)
  local hx, hy, hz = Nv.GET_PED_BONE_COORDS(ped, HEAD, 0.0, 0.0, 0.0)
  local ex, ey, ez = Nv.GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(vehicle, hx + attached[1], hy + attached[2], hz + attached[3])
  local dx, dy, dz = direction(height, side)
  N.POINT_CAM_AT_ENTITY(cam, vehicle, ex + dx * 50.0, ey + dy * 50.0, ez + dz * 50.0, true)
end

--- the aiming point -------------------------------------------------------------------------------

local WHITE, RED = {255, 255, 255}, {230, 40, 40}
local target = native.ref()

local function dot(pixels, c, alpha) N.DRAW_RECT(0.5, 0.5, pixels / 1280.0, pixels / 720.0, c[1], c[2], c[3], alpha) end

-- The game draws its own only with its own camera. Shots go where this one is.
local function draw_point(me)
  if Nb.IS_HUD_HIDDEN() then return end
  local colour = WHITE
  if Nb.GET_ENTITY_PLAYER_IS_FREE_AIMING_AT(me, target) then
    local entity = target:int()
    if Nb.IS_ENTITY_A_PED(entity) and not Nb.IS_ENTITY_DEAD(entity) then colour = RED end
  end
  dot(5, {0, 0, 0}, 150)
  dot(3, colour, 235)
end

--- switching --------------------------------------------------------------------------------------

local function save(name, value)
  settings[name] = value
  storage.set(name, value)
end

function M.switch(on)
  save("on", on)
  if not on then close() end
end

local held_since, switched, zoom = nil, false, 0
local function watch_shortcut()
  local button = SHORTCUTS[settings.shortcut]
  if not button then return end
  if not pad.down(button) or pad.down("LB") or pad.down("RB") then held_since, switched = nil, false return end
  if not held_since then held_since = game.time() end
  if game.time() - held_since > TAP_MS then pad.hide(button) end
  if switched or game.time() - held_since < HOLD_MS then return end
  switched = true
  M.switch(not settings.on)
  if button == "Back" then N.SET_FOLLOW_PED_CAM_VIEW_MODE(zoom) end
end

local function on_off(w, menu, label, name, change)
  menu:List(label, {w.off, w.on}, settings[name] and 2 or 1, function(_, i) change(i == 2) end)
end

local function build_menu()
  local w = words()
  local menu = Menu.new(w.title, nil)
  on_off(w, menu, w.view, "on", M.switch)
  on_off(w, menu, w.foot, "foot", function(v) save("foot", v) end)
  on_off(w, menu, w.vehicle, "vehicle", function(v) save("vehicle", v) end)
  local fovs, at = {}, 1
  for fov = 45, 85, 5 do
    fovs[#fovs + 1] = fov
    if fov == settings.fov then at = #fovs end
  end
  menu:List(w.fov, fovs, at, function(fov) save("fov", fov) end)
  menu:List(w.shortcut, w.shortcuts, settings.shortcut, function(_, i) save("shortcut", i) end)
  return menu
end

--- every frame ------------------------------------------------------------------------------------

local free_at = 0

local function update()
  local ped, me = N.PLAYER_PED_ID(), N.PLAYER_ID()
  if not pad.down("Back") then zoom = N.GET_FOLLOW_PED_CAM_VIEW_MODE() end
  watch_shortcut()
  M.cam, M.kind, M.aiming = cam, kind, false
  if not settings.on then return end
  local why = reason(ped, me)
  local vehicle = not why and Nb.IS_PED_IN_ANY_VEHICLE(ped, false) and N.GET_VEHICLE_PED_IS_IN(ped, false) or 0
  if not why and not settings[vehicle ~= 0 and "vehicle" or "foot"] then why = "off here" end
  M.why = why
  if why then
    close()
    M.cam, M.kind = nil, nil
    free_at = game.time() + 150
    return
  end
  if game.time() < free_at then return end
  local aiming = Nb.IS_AIM_CAM_ACTIVE()
  if vehicle ~= 0 then look_from_seat(ped, vehicle, aiming) else look_on_foot(ped, aiming) end
  N.SET_CAM_FOV(cam, settings.fov + 0.0)
  if not Menu.IsOpen() then N.DISABLE_CONTROL_ACTION(0, 0, true) end
  if aiming then draw_point(me) end
  M.cam, M.kind, M.aiming = cam, kind, aiming
end

function tick()
  update()
  Menu.Update(nil, build_menu)
end

function on_stop() close() end
