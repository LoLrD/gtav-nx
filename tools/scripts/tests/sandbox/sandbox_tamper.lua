-- sandbox_tamper.lua (sandbox_test.lua): tries to break every other mod through shared tables.
string.upper = function() return "broken" end
string.rep = nil
math.floor = nil
N.PLAYER_PED_ID = function() return "broken" end
PLAYER.PLAYER_PED_ID = nil
rawset(string, "format", nil)
_G.wait = function() error("broken") end
pcall(function() getmetatable("").__index = {} end)
pcall(function() getmetatable(string).__index = {} end)
shared.tamper_saw_own_change = string.upper("x") == "broken"
shared.tamper_done = true
