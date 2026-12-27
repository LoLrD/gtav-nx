-- libs_test.lua: lib/events.lua and lib/ui.lua against the game. Run alone with
-- --gtav_scripts_test=true. Logs PASS/FAIL lines and "libs test done: N failure(s)".
require("testkit").ready()  -- save loaded, and the runner has stopped pressing A (it selects in menus)
local events = require("events")
local ui = require("ui")
local failures = 0
local function check(name, ok, detail)
  if not ok then failures = failures + 1 end
  log((ok and "PASS " or "FAIL ") .. name .. (detail ~= nil and (": " .. tostring(detail)) or ""))
end
local function wait_until(cond, ms) local t0 = game.time() while not cond() and game.time() - t0 < ms do wait(100) end return cond() end

while Nb.GET_IS_LOADING_SCREEN_ACTIVE() or not Nb.IS_SCREEN_FADED_IN() do wait(500) end
wait(65000)  -- past the input script's A presses (the autosave prompt)

-- Every command the libraries use exists in this build.
local used = {"SET_TEXT_FONT", "SET_TEXT_SCALE", "SET_TEXT_COLOUR", "SET_TEXT_CENTRE", "SET_TEXT_WRAP",
  "SET_TEXT_RIGHT_JUSTIFY", "SET_TEXT_OUTLINE", "SET_TEXT_DROP_SHADOW", "BEGIN_TEXT_COMMAND_DISPLAY_TEXT",
  "ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME", "END_TEXT_COMMAND_DISPLAY_TEXT", "DRAW_RECT",
  "BEGIN_TEXT_COMMAND_THEFEED_POST", "END_TEXT_COMMAND_THEFEED_POST_TICKER", "BEGIN_TEXT_COMMAND_DISPLAY_HELP",
  "END_TEXT_COMMAND_DISPLAY_HELP", "BEGIN_TEXT_COMMAND_PRINT", "END_TEXT_COMMAND_PRINT",
  "GET_SCREEN_COORD_FROM_WORLD_COORD", "GET_GAMEPLAY_CAM_COORD", "PLAYER_PED_ID", "PLAYER_ID", "IS_ENTITY_DEAD",
  "GET_ENTITY_MODEL", "IS_PED_IN_ANY_VEHICLE", "GET_VEHICLE_PED_IS_IN", "GET_PED_IN_VEHICLE_SEAT",
  "GET_PLAYER_WANTED_LEVEL", "GET_SELECTED_PED_WEAPON", "GET_FRAME_COUNT"}
local missing = {}
for _, n in ipairs(used) do if not native.exists(n) then missing[#missing + 1] = n end end
check("every command events.lua and ui.lua use exists", #missing == 0, table.concat(missing, " "))

-- ui: draws for a second without errors.
local ok, err = pcall(function()
  for _ = 1, 60 do
    ui.text("libs test", 0.5, 0.1, {scale = 0.5, centre = true, outline = true})
    ui.rect(0.5, 0.2, 0.2, 0.03)
    ui.bar("Progress", 0.6, 0.4, 0.3)
    ui.help("libs test help")
    local x, y, z = Nv.GET_ENTITY_COORDS(N.PLAYER_PED_ID(), true)
    ui.text3d("here", x, y, z + 1.0)
    wait(0)
  end
  ui.notify("libs test ~g~notify")
  ui.subtitle("libs test subtitle", 1000)
end)
check("ui draws without errors", ok, err)
local px, py = ui.world_to_screen(Nv.GET_ENTITY_COORDS(N.PLAYER_PED_ID(), true))
check("world_to_screen finds the player on screen", px and px > 0 and px < 1 and py > 0 and py < 1, tostring(px) .. "," .. tostring(py))

-- events: messages between mods, and game events.
local got
events.on("libs_test:ping", function(v) got = v end)
events.emit("libs_test:ping", 7)
check("emit reaches a handler", got == 7, got)
local once = 0
events.once("libs_test:once", function() once = once + 1 end)
events.emit("libs_test:once") events.emit("libs_test:once")
check("once runs one time", once == 1, once)
local bad = events.on("libs_test:bad", function() error("on purpose") end)
events.emit("libs_test:bad")
check("a failing handler is removed", events.count("libs_test:bad") == 0, events.count("libs_test:bad"))

local frames = 0
events.on("frame", function() frames = frames + 1 end)
wait(500)
check("frame events arrive every frame", frames >= 10, frames)

local entered, exited, wanted
events.on("vehicle_entered", function(v, seat) entered = {v, seat} end)
events.on("vehicle_exited", function(v) exited = v end)
events.on("wanted_changed", function(now, before) wanted = {now, before} end)
wait(200)
local model = joaat("blista")
N.REQUEST_MODEL(model)
wait_until(function() return Nb.HAS_MODEL_LOADED(model) end, 5000)
local ped = N.PLAYER_PED_ID()
local x, y, z = Nv.GET_ENTITY_COORDS(ped, true)
local car = N.CREATE_VEHICLE(model, x + 4.0, y, z, 0.0, false, false)
N.SET_MODEL_AS_NO_LONGER_NEEDED(model)
N.SET_PED_INTO_VEHICLE(ped, car, -1)
check("vehicle_entered fires (driver seat)", wait_until(function() return entered ~= nil end, 3000) and entered[1] == car and entered[2] == -1,
  entered and (tostring(entered[1]) .. " seat " .. tostring(entered[2])) or "no event")
N.TASK_LEAVE_VEHICLE(ped, car, 16)
check("vehicle_exited fires", wait_until(function() return exited ~= nil end, 5000) and exited == car, exited)
N.SET_PLAYER_WANTED_LEVEL(N.PLAYER_ID(), 2, false)
N.SET_PLAYER_WANTED_LEVEL_NOW(N.PLAYER_ID(), false)
check("wanted_changed fires", wait_until(function() return wanted ~= nil end, 3000) and wanted[1] == 2, wanted and (wanted[1] .. " from " .. wanted[2]) or "no event")
N.CLEAR_PLAYER_WANTED_LEVEL(N.PLAYER_ID())
N.SET_ENTITY_AS_MISSION_ENTITY(car, true, true)
local ref = native.ref(car)
N.DELETE_VEHICLE(ref)
log("libs test done: " .. failures .. " failure(s)")
