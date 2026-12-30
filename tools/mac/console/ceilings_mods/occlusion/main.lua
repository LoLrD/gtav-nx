local OFF = 101

local off = false

function tick()
  local asked = N.GET_PLAYER_MAX_ARMOUR(N.PLAYER_ID()) == OFF
  if asked then N.DISABLE_OCCLUSION_THIS_FRAME() end
  if asked ~= off then
    off = asked
    log(off and "off" or "on")
  end
end
