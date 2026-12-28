# LeFix Speedometer -> the speedo mod

Speed HUD based on LeFix Speedometer (C++, ScriptHook V). Source: https://github.com/ikt32/gta5-speedometer

## License
LeFix Speedometer is GPL-3.0, and so is this port (a derivative work). The changes are listed below.

## Install / run
- copy the `speedo` folder into `scripts/`. With gtav-recomp's Simple Fuel mod installed it also shows a fuel gauge.
- The menu opens from the port's Mods tab (L + R + Minus).
- Test: `speedo_test.lua` -> `scripts/`, `--gtav_mods_test=true`, run alone.

## Ported
- Units per vehicle domain (road/air/water/rail/bicycle: mph, km/h, knots), speed factor per domain,
  HUD toggle per domain, show in first person, show as passenger.
- Fade in 0.5/s, out 2/s, hidden conditions of isFadeOut (not in vehicle, no control, dead/arrested,
  phone, FPV, passenger), day/night alpha curve.
- LED RPM row with the original's 9-LED formula and shift-flash; damage warning with the pulsing
  intensity formula; vertical speed for aircraft; fuel gauge (from fuel.lua instead of memory).
- Menu: Units, Speed factor, Where to show, Details, Look, Size and place, in English, Russian or Chinese. Its choices
  are kept between sessions.

## Changed / dropped
- No textures: a digital readout drawn with DRAW_RECT and text (big number + unit, LED row or bar). The number and
  the box take their places from the width the game measures for the texts, so they fit every unit, size and language.
- No memory access: RPM is estimated from speed and throttle with a simulated gearbox (speed range split
  into 4-6 gears by class); the gear display is optional and labelled "Simulated gear". Reverse uses
  GET_ENTITY_SPEED_VECTOR when it exists.
- Dropped: dial backgrounds/needles, brand logos, primary-colour needles (a colour list instead), three
  setting slots A/B/C, Manual Transmission (ikt) compatibility, INI files.

## Helpers added inside the mod
`text` (centre/right aligned), `width`, `rect`, `has`, `guard_menu`, `try`/`report`.
