-- sandbox_spin.lua (sandbox_test.lua): never waits; the host's watchdog stops it after a second.
wait(500)
local n = 0
while true do n = n + 1 end
