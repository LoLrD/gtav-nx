# Escort

An original bodyguard mod written for this project.

Install: copy the `escort` folder into `scripts/`. The menu opens from
the port's Mods tab (L + R + Minus), in English, Russian or Chinese.

- **Hire** up to 7 guards: choose the team (bodyguards, SWAT, marines, Merryweather, Families) and
  weapon first (both saved). Guards get armour, good aim, and never flee.
- They join the player's group, so they **follow** on foot, get into the player's vehicle, and fight
  whoever attacks the player.
- **Orders:** follow me; hold this position (they guard the spot); attack: aim at someone and
  press D-pad Right.
- **Options** (saved): invincible guards, map blips. Dismissed guards walk off; dead ones are
  reported and released.

`escort_test.lua` hires through the menu (team, weapon, armour, group, blip, the limit of 7), checks
following, holding position, an attack on a hostile ped, and dismissing. Run it alone with
`--gtav_mods_test=true`.
