-- Chaos Mod (a port of Chaos Mod V's effects, https://github.com/gta-chaos-mod/ChaosModV, GPL-3.0).
-- A derivative work, also under the GPL-3.0. NOTES.md credits the effect authors.
--
-- Every INTERVAL seconds a random effect starts. I starts the next one now.
-- Effects live in lib/chaos_effects.lua; chaos_run("effect_id") starts one by id (also from other
-- mods: chaos_run is put in `shared`, the table every mod shares, and require("chaos_effects").start does the same).

--- settings ------------------------------------------------------------------------------------
local INTERVAL = 30        -- seconds between effects
local TIMED_DURATION = 20  -- seconds a timed effect lasts
local SHORT_DURATION = 15  -- seconds for Chaos Mod's "short" timed effects
local NEXT_KEY = "I"      -- start the next effect now
local NOTIFY = true        -- also post each effect to the notification feed
local BAR_COLOUR = {40, 160, 255}

local S = require("shvdn")
local E = require("chaos_effects")
E.TIMED, E.SHORT = TIMED_DURATION + 0.0, SHORT_DURATION + 0.0

local next_at = game.time() + INTERVAL * 1000
local paused_at = nil       -- game.time() when the timer was paused (pause menu, test run)

function chaos_run(id)
  local status, msg = E.start(id)
  if status == "ok" and NOTIFY then S.UI.Notify("~b~Chaos:~s~ " .. E.by_id[id].name) end
  return status, msg
end
shared.chaos_run = chaos_run  -- the table every mod shares: other mods can call it too
E.chaos_run = chaos_run

local function dispatch()
  local eff = E.pick_random()
  local status, msg = E.start(eff.id)
  if status == "ok" then
    log("chaos: " .. eff.id .. " (" .. eff.name .. ")")
    if NOTIFY then S.UI.Notify("~b~Chaos:~s~ " .. eff.name) end
  elseif status == "fail" then
    log("chaos: " .. eff.id .. " failed to start: " .. tostring(msg))
  end
  next_at = game.time() + INTERVAL * 1000
end

--- UI ------------------------------------------------------------------------------------------

local function draw_timer_bar()
  local left = math.max(0, next_at - (paused_at or game.time()))
  local frac = 1.0 - left / (INTERVAL * 1000)
  S.UI.DrawRect(0.5, 0.006, 1.0, 0.012, 20, 20, 20, 190)
  S.UI.DrawRect(frac / 2, 0.006, frac, 0.012, BAR_COLOUR[1], BAR_COLOUR[2], BAR_COLOUR[3], 230)
end

-- Text right-aligned to x (SET_TEXT_RIGHT_JUSTIFY + SET_TEXT_WRAP), outlined, this frame.
local function draw_right(text, x, y, scale, grey)
  local c = grey and 200 or 255
  N.SET_TEXT_FONT(4)
  N.SET_TEXT_SCALE(0.0, scale)
  N.SET_TEXT_COLOUR(c, c, c, 255)
  N.SET_TEXT_OUTLINE()
  N.SET_TEXT_RIGHT_JUSTIFY(true)
  N.SET_TEXT_WRAP(0.0, x)
  N.BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING")
  N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(text)
  N.END_TEXT_COMMAND_DISPLAY_TEXT(0.0, y)
end

-- Active effects on the right, newest on top; timed ones get a bar and the seconds left.
local function draw_effects()
  local y, t = 0.30, game.time()
  for i = #E.active, 1, -1 do
    local a = E.active[i]
    draw_right(a.eff.name, 0.985, y, 0.42)
    if a.duration > 0 then
      local frac = math.max(0.0, math.min(1.0, (a.ends - t) / (a.ends - a.started)))
      S.UI.DrawRect(0.89, y + 0.038, 0.19, 0.008, 20, 20, 20, 190)
      S.UI.DrawRect(0.795 + 0.19 * frac / 2, y + 0.038, 0.19 * frac, 0.008,
        BAR_COLOUR[1], BAR_COLOUR[2], BAR_COLOUR[3], 230)
      draw_right(string.format("%ds", math.ceil((a.ends - t) / 1000)), 0.79, y + 0.024, 0.3, true)
    end
    y = y + 0.055
  end
end

--- main loop -----------------------------------------------------------------------------------

log(string.format("chaos: %d effects, one every %d s (%s = next now)", #E.effects, INTERVAL, NEXT_KEY))
local was_testing = false
while true do
  if E.test_active then
    -- chaos_test.lua is running the effects one by one: stay out of its way.
    if not was_testing then paused_at = game.time(); was_testing = true end
  else
    if was_testing then was_testing = false end
    local menu = Nb.IS_PAUSE_MENU_ACTIVE()
    if menu and not paused_at then paused_at = game.time() end
    if not menu and paused_at then next_at = next_at + (game.time() - paused_at); paused_at = nil end
    if not menu then
      local alive = Nb.DOES_ENTITY_EXIST(N.PLAYER_PED_ID())
      if key.pressed(NEXT_KEY) or (alive and game.time() >= next_at) then dispatch() end
      local ok, err = pcall(E.update)
      if not ok then log("chaos: update failed: " .. tostring(err)) end
      draw_timer_bar()
      draw_effects()
    end
  end
  wait(0)
end
