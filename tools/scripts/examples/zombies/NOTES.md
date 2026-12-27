# GTAZ zombies -> zombies.lua

Port of GTAZ (C#, SHVDN3 + LemonUI) to the Lua host. Source: https://github.com/McThizzin/GTAZ-ZombieMod

## License
GTAZ is MIT, Copyright (c) 2026 Ruus Hardy (McThizzin). The full MIT notice is kept at the top of
`zombies.lua`; keep it there if this file is shared.

## Install / run
- copy the `zombies` folder into `scripts/` (its `lib/zombies_shared.lua` comes with it) (optional for play, required by the test).
- O opens the menu (GTAZ's default F10 takes screenshots in this build). Mouse/touch work in the menu;
  phones: set `touch_button = true` (or toggle "Touch button (Z)" in World & HUD) for an on-screen "Z" button.
- Test: `zombies_test.lua` -> `scripts/`, run with `--gtav_scripts_test=true`, alone (not with the
  fuel/speedo tests). Looks for `PASS`/`FAIL` lines and `zombies test done: N failure(s)`.

## Ported (faithful where possible)
- Zombie setup (MakeZombieLike): relationship group hostile to player/civilians/cops/gangs, config
  flags, combat attributes, no evasive dive, avoid water/ladders, no speech/pain audio, gore damage packs.
- ZombieAI state machine: wander (TASK_WANDER_IN_AREA, re-issued every 2 s) -> chase
  (TASK_FOLLOW_TO_OFFSET_OF_ENTITY, stuck re-issue) -> attack (hysteresis +1 m, cooldown, damage to
  ped, or to the vehicle body/engine if the target is in one). Walker/runner stats and update cadence.
  Perception: LOS within vision range, hearing range x2 for the player. Zombies don't swim. Gurgle sounds.
- ZombieSystem: ambient spawn every 0.7 s in batches of 2-4 via GET_SAFE_COORD_FOR_PED (FindSafePosition),
  night runners (20:00-05:00, 40%), despawn by distance, spawn queue streaming models (3 per frame, 8 s expiry).
- HordeSystem (simplified): timed hordes (interval +-30%), night horde chance at nightfall, horde blip at
  the centroid, members march (TASK_GO_TO_COORD_ANY_MEANS) and break off to chase when they perceive the player.
- WorldSystem/GameplaySettings: no cops, no traffic, optional no pedestrians, disable phone / character switch.
- Menu (menu.lua): mode toggle, spawn nearby, start horde, kill/remove all, Zombies/Hordes/World settings.

## Added for this port
- "Infect nearby peds": ambient peds within 60 m become zombies (GET_RANDOM_PED_AT_COORD / GET_CLOSEST_PED;
  mission peds, peds in vehicles and the player's group are skipped). GTAZ itself clears ambient peds.
- Survival HUD (top right): kills (by the player: GET_PED_SOURCE_OF_DEATH / damaged-by-player), survival time,
  zombie count, horde size; death message with best run.

## Dropped
Survivors, factions, territories, recruits, persistence/INI, trainer, soft aim, ped budget manager,
time scale, horde sweep path/Horder leader/immunity, burn damage (it only existed because of config flag 430).
Defaults are smaller than GTAZ's (25 ambient / 40 max instead of 80/120; hordes 15/25) for the 360 ped pool.

## Platform notes / guesses to verify in game
- The GTAZ zombie clipset and zombie attack anims are later DLC: the script tries them, then falls back to
  `move_m@drunk@verydrunk` and the game's unarmed melee (TASK_COMBAT_PED). The log line
  `zombie walk clipset: ...` says which was used. Clip sets are requested via REQUEST_CLIP_SET or the older
  REQUEST_ANIM_SET name, whichever exists.
- Config flags above 300 (GTAZ's 430) are left out in case the 2014 flag table is shorter.
- Relationship group names (CIVMALE, COP, AMBIENT_GANG_*...) are hashed by name.
- PLAY_PAIN is called with 3 args as GTAZ does.

## Helpers added inside the mod (not in shvdn.lua)
`has`/`first` (cached native.exists, first existing name), `release`/`delete` with native.ref handles,
`find_safe_position`, `guard_menu` (see below), `touch_button`, `try`/`report` (pcall + throttled log).

`guard_menu`: menu.lua's open-menu stack is module-local and libraries load once for all scripts, so two
scripts calling `Menu.Update` both react to the same key press on whichever menu is open. The guard wraps
`Menu.Update` once (shared) so only the script that opened the menu drives it (an owner that stops
updating for 60 frames is released). Better fixed in menu.lua itself (a stack per script_name()).
