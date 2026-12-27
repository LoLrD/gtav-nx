-- sandbox_bomb.lua (sandbox_test.lua): keeps allocating until the host's memory limit stops it.
local t, i = {}, 0
while true do
  i = i + 1
  t[i] = string.rep("x", 1 << 20) .. i
  if i % 8 == 0 then wait(0) end
end
