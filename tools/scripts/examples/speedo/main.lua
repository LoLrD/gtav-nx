-- speedo.lua: a speed HUD while in a vehicle, drawn with rectangles and text.
-- Based on LeFix Speedometer (C++, ScriptHook V) by LeFix, GPL-3.0:
-- https://github.com/ikt32/gta5-speedometer. A derivative work, also under the GPL-3.0 (NOTES.md
-- lists what changed).
--
-- Ported by pm-rxtech for gtav-recomp. The menu opens from the port's Mods tab: units, speed factor and HUD toggle per vehicle
-- type, features, colours, size and position.
--
-- The original draws textures (dials, needles) and reads RPM, gear and fuel from memory. This build
-- has neither custom textures nor memory access, so this is a digital speedometer: the speed, an
-- RPM bar or LED row estimated from speed and throttle, an optional simulated gear, the fuel level
-- from fuel.lua (lib/fuel_shared.lua) when it runs, engine damage and vertical speed for aircraft.

local S = require("shvdn")
local Menu = require("menu")

local settings = {
  menu_key = "F3",
  touch_button = game.platform() == "ios" or game.platform() == "android",       -- a small "S" button on screen that opens the menu (phones)
  touch_x = 0.975, touch_y = 0.44,
  enabled = true,
  -- per vehicle domain: road, air, water, rail, bicycle
  units = {road = "km/h", air = "knots", water = "knots", rail = "km/h", bicycle = "km/h"},
  speed_factor = {road = 1.0, air = 1.0, water = 1.0, rail = 1.0, bicycle = 1.0},
  domains = {road = true, air = true, water = true, rail = true, bicycle = true},
  -- features
  rpm = "LEDs",               -- "Off", "Bar", "LEDs" (estimated from speed and throttle)
  gear = false,               -- simulated gear (estimate, not the real gearbox)
  fuel = true,                -- fuel gauge when fuel.lua runs
  damage = true,              -- engine damage warning
  vertical = true,            -- vertical speed for aircraft
  show_in_fpv = true,
  show_as_passenger = false,
  -- visual
  color = "White",
  background_alpha = 0.6,
  day_night_alpha = true,
  -- placement
  size = 1.0,
  x = 0.90, y = 0.86,
}

local COLORS = {White = {255, 255, 255}, Orange = {255, 150, 30}, Cyan = {80, 220, 255}, Green = {90, 230, 90},
                Red = {240, 60, 60}, Yellow = {250, 220, 60}}
local COLOR_NAMES = {"White", "Orange", "Cyan", "Green", "Red", "Yellow"}
local UNIT_FACTOR = {["mph"] = 2.23693629, ["km/h"] = 3.6, ["knots"] = 1.94384449, ["m/s"] = 1.0}
-- LED colours (the original's default ...Extended.ini palette: green, yellow, red)
local LED = {{60, 220, 60}, {60, 220, 60}, {60, 220, 60}, {150, 230, 50}, {230, 230, 40}, {240, 190, 30},
             {240, 120, 20}, {240, 50, 20}, {240, 20, 20}}

local okshared, shared = pcall(require, "speedo_shared")
if not okshared or type(shared) ~= "table" then shared = {} end
shared.settings = settings
local okfuel, fuel_shared = pcall(require, "fuel_shared")
if not okfuel or type(fuel_shared) ~= "table" then fuel_shared = nil end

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
  if v == nil then v = native.exists(name) and true or false exists_cache[name] = v end
  return v
end
local function me() return N.PLAYER_PED_ID() end
local function player() return N.PLAYER_ID() end
local function clamp(v, a, b) return v < a and a or (v > b and b or v) end
local function frame_time()
  local t = Nf.GET_FRAME_TIME()
  if t <= 0 or t > 0.5 then t = 1 / 30 end
  return t
end
local function control_pressed(c)
  return Nb.IS_CONTROL_PRESSED(2, c) or Nb.IS_DISABLED_CONTROL_PRESSED(2, c)
end

local function my_menu_open() return Menu.IsOpen() end  -- (menu.lua keeps one stack per script)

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

local function text(s, x, y, scale, r, g, b, a, font, align)
  N.SET_TEXT_FONT(font or 0)
  N.SET_TEXT_SCALE(0.0, scale + 0.0)
  N.SET_TEXT_COLOUR(r, g, b, math.floor(clamp(a, 0, 255)))
  if align == "centre" then
    N.SET_TEXT_CENTRE(true)
  elseif align == "right" then
    N.SET_TEXT_WRAP(0.0, x + 0.0)
    N.SET_TEXT_RIGHT_JUSTIFY(true)
  end
  N.BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(s)
  N.END_TEXT_COMMAND_DISPLAY_TEXT(x + 0.0, y + 0.0)
end
local function rect(x, y, w, h, r, g, b, a)
  N.DRAW_RECT(x + 0.0, y + 0.0, w + 0.0, h + 0.0, r, g, b, math.floor(clamp(a, 0, 255)))
end

--- vehicle data (the original's VehicleData, without memory reads) ------------------------------

local CLASS_DOMAIN = {[13] = "bicycle", [14] = "water", [15] = "air", [16] = "air", [21] = "rail"}
local veh = {handle = 0, domain = "road", class = 0, vmax = 50.0, gears = 5}
local rpm, fade, a_time, a_dmg, dmg_up = 0.0, 0.0, 1.0, 0.0, true

local function update_vehicle(v)
  if v == veh.handle then return end
  veh.handle = v
  if v == 0 then return end
  veh.class = N.GET_VEHICLE_CLASS(v)
  veh.domain = CLASS_DOMAIN[veh.class] or "road"
  local vmax = Nf.GET_VEHICLE_ESTIMATED_MAX_SPEED(v)
  veh.vmax = vmax > 5.0 and vmax or 50.0
  veh.gears = (veh.class == 7 or veh.class == 6) and 6 or (veh.class == 8 and 5 or (veh.class >= 10 and veh.class <= 12 and 4 or 5))
end

-- Simulated gear and RPM: the speed range is split evenly into the gears.
local function estimate(speed, throttle, running)
  if not running then return 0.0, 0 end
  local ratio = clamp(speed / veh.vmax, 0.0, 1.0) * veh.gears
  local gear = clamp(math.floor(ratio) + 1, 1, veh.gears)
  local within = ratio - (gear - 1)
  local target = 0.2 + 0.75 * within
  if speed < 1.0 then target = 0.2 + 0.5 * throttle end
  if throttle > 0 then target = target + 0.05 end
  return clamp(target, 0.0, 1.0), gear
end

-- The original's isFadeOut.
local function hidden(pl, v)
  if not settings.domains[veh.domain] then return true end
  if not Nb.IS_PED_IN_ANY_VEHICLE(pl, false) then return true end
  if not Nb.DOES_ENTITY_EXIST(pl) or not Nb.IS_PLAYER_CONTROL_ON(player()) then return true end
  if Nb.IS_ENTITY_DEAD(pl) or Nb.IS_PLAYER_BEING_ARRESTED(player(), true) then return true end
  if has("IS_PED_RUNNING_MOBILE_PHONE_TASK") and Nb.IS_PED_RUNNING_MOBILE_PHONE_TASK(pl) then return true end
  if not settings.show_in_fpv and has("GET_FOLLOW_VEHICLE_CAM_VIEW_MODE") and N.GET_FOLLOW_VEHICLE_CAM_VIEW_MODE() == 4 then return true end
  if not settings.show_as_passenger and N.GET_PED_IN_VEHICLE_SEAT(v, -1) ~= pl then return true end
  return false
end

local function update_alpha_time()
  if not settings.day_night_alpha then a_time = 1.0 return end
  local t = N.GET_CLOCK_HOURS() + N.GET_CLOCK_MINUTES() / 60.0
  if t < 4 then a_time = 0.8
  elseif t < 8 then a_time = 0.8 + (t - 4) / 4 * 0.3
  elseif t < 18 then a_time = 1.1
  elseif t < 22 then a_time = 1.1 - (t - 18) / 4 * 0.3
  else a_time = 0.8 end
  a_time = math.min(a_time, 1.0)
end

--- drawing -------------------------------------------------------------------------------------

local function draw(v, speed_ms, gear, reverse)
  local s = settings.size
  local x, y = settings.x, settings.y
  local col = COLORS[settings.color] or COLORS.White
  local A = 255 * fade * a_time
  local unit = settings.units[veh.domain] or "km/h"
  local value = speed_ms * UNIT_FACTOR[unit] * (settings.speed_factor[veh.domain] or 1.0)
  local w, h = 0.105 * s, 0.075 * s
  rect(x, y, w, h, 0, 0, 0, 255 * settings.background_alpha * fade)
  -- speed
  local shown = string.format("%d", math.floor(value + 0.5))
  text(shown, x + w / 2 - 0.022 * s, y - 0.034 * s, 0.85 * s, col[1], col[2], col[3], A, 4, "right")
  text(unit == "knots" and "kt" or unit, x + w / 2 - 0.004 * s, y - 0.002 * s, 0.3 * s, col[1], col[2], col[3], A * 0.85, 0, "right")
  shared.value, shared.unit, shared.text = math.floor(value + 0.5), unit, shown
  -- gear (simulated)
  if settings.gear and veh.domain == "road" then
    local g = reverse and "R" or (speed_ms < 0.5 and rpm < 0.01 and "N" or tostring(gear))
    local flash = rpm > 0.95 and (game.time() % 200) < 100
    text(g, x - w / 2 + 0.008 * s, y - 0.030 * s, 0.6 * s, flash and 240 or col[1], flash and 60 or col[2], flash and 60 or col[3], A, 4)
  end
  -- RPM (estimated)
  if veh.domain == "road" and settings.rpm ~= "Off" then
    local ry = y - h / 2 - 0.009 * s
    if settings.rpm == "Bar" then
      rect(x, ry, w, 0.008 * s, 0, 0, 0, 255 * settings.background_alpha * fade)
      local c = rpm > 0.85 and {240, 40, 30} or col
      rect(x - w / 2 + w * rpm / 2, ry, w * rpm, 0.006 * s, c[1], c[2], c[3], A)
    else
      -- the original's LED formula: avgRpm = 1.2 + 0.5r + 2.2r^2 + 5.2r^3
      local avg = rpm > 0.1 and (1.2 + 0.5 * rpm + 2.2 * rpm * rpm + 5.2 * rpm * rpm * rpm) or 0.0
      if settings.gear and rpm > 0.95 and (game.time() % 200) < 100 then avg = 0.0 end
      local gap = w / 9
      for i = 0, 8 do
        local c = LED[i + 1]
        local on = avg > i
        rect(x - w / 2 + gap * (i + 0.5), ry, gap * 0.7, 0.008 * s, on and c[1] or 40, on and c[2] or 40, on and c[3] or 40,
          on and A or A * 0.6)
      end
    end
  end
  -- fuel (fuel.lua)
  local fy = y + h / 2 - 0.006 * s
  if settings.fuel and fuel_shared and fuel_shared.vehicles then
    local e = fuel_shared.vehicles[v]
    if e and e.level then
      local lw = (w - 0.012 * s) * clamp(e.level, 0, 1)
      rect(x, fy, w - 0.012 * s, 0.005 * s, 60, 60, 60, A * 0.8)
      local low = e.level <= 0.2
      rect(x - (w - 0.012 * s) / 2 + lw / 2, fy, lw, 0.005 * s, low and 230 or 200, low and 20 or 100, low and 20 or 10, A)
    end
  end
  -- engine damage
  if settings.damage then
    local eh = Nf.GET_VEHICLE_ENGINE_HEALTH(v)
    local dmg = clamp((1000.0 - eh) / 1000.0, 0.0, 1.0)
    if dmg > 0.2 then
      local amax = (dmg - 0.2) / 0.8
      local amin = amax - 0.5
      local dt = frame_time()
      if dmg_up then a_dmg = a_dmg + dt * (amax - amin) dmg_up = a_dmg < amax
      else a_dmg = a_dmg - dt * (amax - amin) dmg_up = a_dmg < amin end
      text("ENGINE", x - w / 2 + 0.006 * s, y + 0.004 * s, 0.25 * s, 240, 40, 30, A * clamp(0.3 + a_dmg, 0, 1), 0)
    end
  end
  -- vertical speed (aircraft)
  if settings.vertical and veh.domain == "air" then
    local _, _, vz = Nv.GET_ENTITY_VELOCITY(v)
    text(string.format("%+.1f m/s", vz), x - w / 2 + 0.006 * s, y - 0.032 * s, 0.28 * s, col[1], col[2], col[3], A, 0)
  end
end

--- update --------------------------------------------------------------------------------------

local rare = 0
local function update()
  local pl = me()
  local v = Nb.DOES_ENTITY_EXIST(pl) and N.GET_VEHICLE_PED_IS_USING(pl) or 0
  if v ~= 0 and Nb.DOES_ENTITY_EXIST(v) then update_vehicle(v) end
  rare = rare + 1
  if rare >= 100 then
    rare = 0
    update_alpha_time()
  end
  local dt = frame_time()
  local hide = v == 0 or not Nb.DOES_ENTITY_EXIST(v) or hidden(pl, v)
  if my_menu_open() and v ~= 0 then hide = false end
  if hide then fade = math.max(0.0, fade - 2.0 * dt) else fade = math.min(1.0, fade + 0.5 * dt) end
  shared.visible = fade > 0.0
  shared.fade = fade
  if fade <= 0.0 or v == 0 or not Nb.DOES_ENTITY_EXIST(v) then return end
  local speed = Nf.GET_ENTITY_SPEED(v)
  local throttle = N.GET_PED_IN_VEHICLE_SEAT(v, -1) == pl and control_pressed(71) and 1.0 or 0.0
  local reverse = false
  if has("GET_ENTITY_SPEED_VECTOR") then
    local _, fy = Nv.GET_ENTITY_SPEED_VECTOR(v, true)
    reverse = fy < -0.5
  end
  local target, gear = estimate(speed, throttle, Nb.GET_IS_VEHICLE_ENGINE_RUNNING(v))
  -- needle inertia, as the original's updateRotation
  local step = 2.5 * dt
  if target > rpm + step then rpm = rpm + step elseif target < rpm - step then rpm = rpm - step else rpm = target end
  shared.rpm = rpm
  draw(v, speed, gear, reverse)
end

--- menu --------------------------------------------------------------------------------------

local function index_of(t, v)
  for i, x in ipairs(t) do if x == v then return i end end
  return 1
end
local function steps(from, to, step)
  local t = {}
  local n = math.floor((to - from) / step + 0.5)
  for i = 0, n do t[#t + 1] = math.floor((from + i * step) * 1000 + 0.5) / 1000 end
  return t
end
local function list_in(m, label, tbl, key, values)
  return m:List(label, values, index_of(values, tbl[key]), function(v) tbl[key] = v end)
end
local function toggle_in(m, label, tbl, key)
  return m:Toggle(label, tbl[key], function(on) tbl[key] = on end)
end

local DOMAINS = {{"Road", "road", {"mph", "km/h"}}, {"Air", "air", {"mph", "km/h", "knots"}},
                 {"Water", "water", {"mph", "km/h", "knots"}}, {"Rail", "rail", {"mph", "km/h"}},
                 {"Bicycle", "bicycle", {"mph", "km/h"}}}

local main = Menu.new("Speedometer", "SPEED HUD")
local enabled_item = toggle_in(main, "Mod enabled", settings, "enabled")

local um = Menu.new("Speedometer", "UNITS")
for _, d in ipairs(DOMAINS) do list_in(um, d[1], settings.units, d[2], d[3]) end
main:Submenu("Units", um)

local fm = Menu.new("Speedometer", "SPEED FACTOR")
for _, d in ipairs(DOMAINS) do list_in(fm, d[1], settings.speed_factor, d[2], steps(0.5, 2.0, 0.1)) end
main:Submenu("Speed factor", fm)

local tm = Menu.new("Speedometer", "TOGGLE HUD")
for _, d in ipairs(DOMAINS) do toggle_in(tm, d[1], settings.domains, d[2]) end
main:Submenu("Toggle HUD", tm)

local feat = Menu.new("Speedometer", "FEATURES")
list_in(feat, "RPM (estimated)", settings, "rpm", {"Off", "Bar", "LEDs"})
toggle_in(feat, "Simulated gear", settings, "gear")
toggle_in(feat, "Fuel gauge (Simple Fuel)", settings, "fuel")
toggle_in(feat, "Engine damage", settings, "damage")
toggle_in(feat, "Vertical speed", settings, "vertical")
toggle_in(feat, "Show in first person", settings, "show_in_fpv")
toggle_in(feat, "Show as passenger", settings, "show_as_passenger")
main:Submenu("Features", feat)

local vm = Menu.new("Speedometer", "VISUAL")
list_in(vm, "Colour", settings, "color", COLOR_NAMES)
list_in(vm, "Background alpha", settings, "background_alpha", steps(0.0, 1.0, 0.1))
toggle_in(vm, "Day/night alpha", settings, "day_night_alpha")
main:Submenu("Visual", vm)

local pm = Menu.new("Speedometer", "PLACEMENT")
list_in(pm, "HUD size", settings, "size", steps(0.5, 2.0, 0.1))
list_in(pm, "Position X", settings, "x", steps(0.05, 0.95, 0.01))
list_in(pm, "Position Y", settings, "y", steps(0.05, 0.95, 0.01))
main:Submenu("Placement", pm)
toggle_in(main, "Touch button (S)", settings, "touch_button")

shared.menus = {main = main, units = um, factor = fm, toggle = tm, features = feat, visual = vm, placement = pm}

function tick()
  if settings.enabled then
    try(update)
  else
    fade = 0.0
    shared.visible = false
  end
  enabled_item.value = settings.enabled
  if settings.touch_button then try(touch_button, "S", settings.touch_x, settings.touch_y, main) end
  try(Menu.Update, settings.menu_key, main)
end

log("Speedometer loaded: " .. settings.menu_key .. " opens the menu")
