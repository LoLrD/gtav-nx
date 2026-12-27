-- ui.lua: drawing and messages for mods, on the game's own commands (call the draw functions
-- every frame from tick(): the game draws them for one frame).
--
--   local ui = require("ui")
--   ui.text("Hello", 0.5, 0.1, {scale = 0.6, centre = true, colour = {255, 200, 0, 255}})
--   ui.rect(0.5, 0.5, 0.2, 0.05, {0, 0, 0, 160})
--   ui.bar("Fuel", 0.35, 0.9, 0.92)                    -- a labelled progress bar (0..1)
--   ui.notify("Saved ~g~your car")                      -- the feed above the map
--   ui.help("Press ~INPUT_CONTEXT~ to open")            -- top left help box
--   ui.subtitle("Get in the car", 3000)                 -- bottom subtitle
--   ui.text3d("Stash", x, y, z)                         -- text at a world position
--
-- Coordinates are 0..1 of the screen (x right, y down). Colours are {r, g, b, a} (0..255).
-- Text accepts the game's colour codes: ~r~ red, ~g~ green, ~b~ blue, ~y~ yellow, ~s~ normal.

local M = {}

M.WHITE = {255, 255, 255, 255}
M.BLACK = {0, 0, 0, 255}
M.SHADOW = {0, 0, 0, 160}
M.ACCENT = {20, 90, 160, 230}

local function col(c, d) c = c or d return c[1], c[2], c[3], c[4] or 255 end

-- The game's text commands take at most ~99 characters per component.
local function add_text(s)
  s = tostring(s)
  for i = 1, #s, 99 do N.ADD_TEXT_COMPONENT_SUBSTRING_PLAYER_NAME(s:sub(i, i + 98)) end
end

-- opts: scale (0.35), font (0 = the game's default; 4 = condensed, 7 = pricedown), colour,
-- centre (true), right (an x to right-align to), wrap (an x to wrap at), outline, shadow.
function M.text(s, x, y, opts)
  opts = opts or {}
  N.SET_TEXT_FONT(opts.font or 0)
  N.SET_TEXT_SCALE(0.0, (opts.scale or 0.35) + 0.0)
  N.SET_TEXT_COLOUR(col(opts.colour or opts.color, M.WHITE))
  if opts.centre or opts.center then N.SET_TEXT_CENTRE(true) end
  if opts.right then
    N.SET_TEXT_WRAP(0.0, opts.right + 0.0)
    N.SET_TEXT_RIGHT_JUSTIFY(true)
  elseif opts.wrap then
    N.SET_TEXT_WRAP(x + 0.0, opts.wrap + 0.0)
  end
  if opts.outline then N.SET_TEXT_OUTLINE() end
  if opts.shadow then N.SET_TEXT_DROP_SHADOW() end
  N.BEGIN_TEXT_COMMAND_DISPLAY_TEXT("STRING")
  add_text(s)
  N.END_TEXT_COMMAND_DISPLAY_TEXT(x + 0.0, y + 0.0)
end

-- A filled rectangle, centred on x, y.
function M.rect(x, y, w, h, colour)
  N.DRAW_RECT(x + 0.0, y + 0.0, w + 0.0, h + 0.0, col(colour, M.SHADOW))
end

-- A filled rectangle from its top left corner.
function M.box(left, top, w, h, colour)
  M.rect(left + w / 2, top + h / 2, w, h, colour)
end

-- A progress bar with a label: value 0..1 at (x = left, y = top), width w (0.15).
function M.bar(label, value, x, y, opts)
  opts = opts or {}
  local w, h = opts.width or 0.15, opts.height or 0.012
  value = math.max(0, math.min(1, value or 0))
  M.box(x - 0.004, y - 0.03, w + 0.008, h + 0.036, opts.background or M.SHADOW)
  if label then M.text(label, x, y - 0.028, {scale = 0.3}) end
  M.box(x, y, w, h, {60, 60, 60, 200})
  M.box(x, y, w * value, h, opts.colour or opts.color or M.ACCENT)
end

-- A message in the feed (above the map). blink: flash it.
function M.notify(s, blink)
  N.BEGIN_TEXT_COMMAND_THEFEED_POST("STRING")
  add_text(s)
  return N.END_TEXT_COMMAND_THEFEED_POST_TICKER(blink and true or false, true)
end

-- The help box at the top left, for this frame (call it every frame to keep it up), with a beep
-- the first time if beep is true.
function M.help(s, beep)
  N.BEGIN_TEXT_COMMAND_DISPLAY_HELP("STRING")
  add_text(s)
  N.END_TEXT_COMMAND_DISPLAY_HELP(0, false, beep and true or false, -1)
end

-- A subtitle at the bottom for ms milliseconds (2500).
function M.subtitle(s, ms)
  N.BEGIN_TEXT_COMMAND_PRINT("STRING")
  add_text(s)
  N.END_TEXT_COMMAND_PRINT(ms or 2500, true)
end

-- Where a world position is on screen: x, y (0..1), or nil when it is behind the camera.
local sx, sy
function M.world_to_screen(x, y, z)
  sx, sy = sx or native.ref(), sy or native.ref()
  if not Nb.GET_SCREEN_COORD_FROM_WORLD_COORD(x + 0.0, y + 0.0, z + 0.0, sx, sy) then return nil end
  return sx:float(), sy:float()
end

-- Text at a world position (centred), smaller with distance. opts as text(); max_distance (50 m).
function M.text3d(s, x, y, z, opts)
  opts = opts or {}
  local px, py = M.world_to_screen(x, y, z)
  if not px then return false end
  local cx, cy, cz = Nv.GET_GAMEPLAY_CAM_COORD()
  local d = math.sqrt((cx - x) ^ 2 + (cy - y) ^ 2 + (cz - z) ^ 2)
  if d > (opts.max_distance or 50) then return false end
  local scale = (opts.scale or 0.5) * math.max(0.4, 1 - d / (opts.max_distance or 50))
  M.text(s, px, py, {scale = scale, centre = true, colour = opts.colour or opts.color, font = opts.font,
                     outline = opts.outline ~= false})
  return true
end

return M
