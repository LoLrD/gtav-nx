# Chaos Mod port (Lua host, Xbox 360 build)

A port of effects from [Chaos Mod V](https://github.com/gta-chaos-mod/ChaosModV) to the game's Lua
script host. Every 30 s a random effect starts; timed effects run 20 s (Chaos Mod's "short" ones 15 s)
and undo themselves when they end.

## License and credits

Chaos Mod V (https://github.com/gta-chaos-mod/ChaosModV) is GPL-3.0, and so is this port: these
files are a derivative work of its effect sources (`ChaosMod/Effects/db/**`). The effects were
designed and written by the Chaos Mod V contributors. Every effect in `lib/chaos_effects.lua` names
its original source file, and the 33 whose source names an author keep that credit
(`author = ...`): dzwdz, Gorakh, Joshuax8, Juhana, Last0xygen, Lucas7yoshi, Lunascape (from Bus
Bois), Marvis, Netux, ProfessorBiddle, Rylxnd, Slothersbee and yzimroni.

The changes from the original are listed under "How it differs from Chaos Mod" below.

## Files and install

| File | Goes to | |
|---|---|---|
| `main.lua` | `scripts/chaos/` | the mod: timer, random pick, notification, timer bar, active-effect list |
| `lib/chaos_effects.lua` | `scripts/chaos/lib/` | every effect, plus the runner (start/tick/stop, pcall, skip detection) |
| `chaos_test.lua` | `scripts/` (only for a test run; `tools/scripts/run_tests.sh`) | unattended test, `--gtav_scripts_test=true` |

`scripts/lib/shvdn.lua` must be there too (for the notification and drawing helpers).

- **I** starts the next effect now. Settings (interval, durations, key) are at the top of `main.lua`.
- `chaos_run("effect_id")` starts an effect by id. It's a global of the mod and is also put in
  `shared` (`shared.chaos_run`), the table every mod shares, so other mods can call it while Chaos
  runs. Without the mod, `require("chaos_effects").start(id)` does the same (then call `.update()` every frame).
- `require()` returns the same library table to every script, so the mod and `chaos_test.lua`
  share the active-effect list; the test sets `test_active` and the mod pauses its timer.

## How it differs from Chaos Mod

- **"All peds / all vehicles"**: there's no entity pool without memory access. The library samples
  the world around the player (110 m) with commands that return one entity at a time:
  `GET_CLOSEST_PED` / `GET_CLOSEST_VEHICLE` at random points, `GET_RANDOM_PED_AT_COORD`,
  `GET_RANDOM_VEHICLE_IN_SPHERE`, plus every vehicle's occupants, into a cache that `update()` keeps
  fresh (6 samples a frame, occupants every 30 frames). One-shot effects do a full 48-point refresh
  first. So "everyone" means most peds and vehicles near the player, not literally all of them.
  `GET_PED_NEARBY_PEDS` isn't used: a `native.ref` holds only 4 words.
- **No `WAIT` inside ticks**: Chaos Mod runs each effect in its own fiber. Here all effects tick in
  one coroutine, so waits inside ticks were turned into timers (Heavy Recoil spreads its kick over 10
  ticks, Detonate Current Vehicle is a 6 s timed effect, Ignite Player stops the fire with a 5 s timer).
  Effect starts may still wait (model loading, one frame for ragdolls).
- **Errors**: start/tick/stop each run in `pcall`. An error logs
  `chaos effect <id> FAILED in <phase>: ...` and ends that effect; a command this version doesn't
  have (`no such script command`), a model not in the game, or a missing DLC asset logs
  `skipped` instead, and the random picker stops choosing that effect.
- Effect sounds, voting, meta effects and the Chaos UI style aren't ported; the timer bar is a
  full-width bar at the top, active effects are listed on the right with their own bars.

## Ported effects (116 effects from 98 source files)

Names and ids are Chaos Mod's. File is under `ChaosMod/Effects/db/`.

| id | name | original file | duration |
|---|---|---|---|
| player_ignite | Ignite Player | Player/PlayerIgnitePlayer.cpp | one-shot |
| player_upupaway | Launch Player Up | Player/PlayerLaunchUp.cpp | one-shot |
| player_ragdoll | Ragdoll | Player/PlayerRagdoll.cpp | one-shot |
| player_invincible | Invincibility | Player/PlayerInvincibility.cpp | 20s |
| player_heal | HESOYAM | Player/PlayerHesoyam.cpp | one-shot |
| player_suicide | Suicide | Player/PlayerSuicide.cpp | one-shot |
| player_drunk | Drunk | Player/PlayerDrunk.cpp | 20s |
| player_superrun | Super Run & Super Jump | Player/PlayerSuperRunJump.cpp | 20s |
| player_keeprunning | Help My W Key Is Stuck | Player/PlayerKeepRunning.cpp | 15s |
| player_rapid_fire | Rapid Fire | Player/PlayerRapidFire.cpp | 20s |
| player_poof | Deadly Aim | Player/PlayerPoof.cpp | 20s |
| player_tpclosestveh | Set Player Into Closest Vehicle | Player/PlayerSetIntoClosestVeh.cpp | one-shot |
| player_randclothes | Randomize Player Clothes | Player/PlayerRandomClothes.cpp | one-shot |
| player_heavyrecoil | Heavy Recoil | Player/PlayerHeavyRecoil.cpp | 20s |
| player_lockcamera | Lock Camera | Player/PlayerLockCamera.cpp | 20s |
| player_movementx5 | 5x Movement Speed | Player/PlayerMovementSpeed.cpp | 20s |
| player_movementx05 | 0.5x Movement Speed | Player/PlayerMovementSpeed.cpp | 15s |
| player_nosprint | No Sprint & No Jump | Player/PlayerNoSprintJump.cpp | 20s |
| player_nospecial | No Special Ability | Player/PlayerNoSpecial.cpp | 20s |
| player_5stars | 5 Wanted Stars | Player/PlayerWantedController.cpp | one-shot |
| player_plus2stars | +2 Wanted Stars | Player/PlayerWantedController.cpp | one-shot |
| player_neverwanted | Never Wanted | Player/PlayerWantedController.cpp | 20s |
| player_pacifist | Pacifist | Player/PlayerPacifist.cpp | 20s |
| peds_ignite | Ignite All Nearby Peds | Peds/PedsIgniteNearby.cpp | one-shot |
| peds_launchnearby | Launch All Nearby Peds Up | Peds/PedsLaunchNearbyPeds.cpp | one-shot |
| peds_ragdoll | Ragdoll Everyone | Peds/PedsRagdoll.cpp | one-shot |
| peds_flee | All Nearby Peds Are Fleeing | Peds/PedsNearbyFlee.cpp | one-shot |
| peds_attackplayer | All Peds Attack Player | Peds/PedsAttackPlayer.cpp | 20s |
| playerveh_exit | Everyone Exits Their Vehicles | Peds/PedsExitVeh.cpp | one-shot |
| peds_hands_up | Hands Up! | Peds/PedsHandsUp.cpp | one-shot |
| spawn_angry_chimp | Spawn Angry Chimp | Peds/PedsSpawnAngryChimp.cpp | one-shot |
| peds_spawn_juggernaut | Spawn Juggernaut | Peds/PedsSpawnJuggernaut.cpp | one-shot |
| peds_spawnfancats | Spawn Fan Cats | Peds/PedsSpawnFanCats.cpp | one-shot |
| spawn_chop | Spawn Companion Doggo | Peds/PedsSpawnCompanionChop.cpp | one-shot |
| peds_spawnballasquad | Spawn Balla Squad | Peds/PedsSpawnBallaSquad.cpp | one-shot |
| peds_ghost | Everyone Is A Ghost | Peds/PedsInvisiblePeds.cpp | 20s |
| peds_remweps | Remove Weapons From Everyone | Peds/PedsStripWeapons.cpp | one-shot |
| peds_explosive | Explosive Peds | Peds/PedsExplosive.cpp | 20s |
| peds_cops | All Peds Are Cops | Peds/PedsCops.cpp | 20s |
| peds_slidy | Slidy Peds | Peds/PedsJumpy.cpp | 20s |
| peds_obliterate | Obliterate All Nearby Peds | Peds/PedsObliterateNearby.cpp | one-shot |
| peds_flip | Spinning Peds | Peds/PedsFlipAll.cpp | 15s |
| peds_busbois | Bus Bois | Peds/PedsBusBois.cpp | one-shot |
| peds_tank_bois | Tanks A Lot | Peds/PedsTankBois.cpp | one-shot |
| peds_mowermates | Mower Mates | Peds/PedsMowerMates.cpp | one-shot |
| peds_scooterbrothers | Scooter Brothers | Peds/PedsScooterBrothers.cpp | one-shot |
| peds_invincible | Everyone Is Invincible | Peds/PedsInvinciblePeds.cpp | 20s |
| peds_eternal_screams | Eternal Screams | Peds/PedsEternalScreams.cpp | 15s |
| player_noragdoll | No Ragdoll | Peds/PedsNoRagdoll.cpp | 20s |
| vehs_upupaway | Launch All Vehicles Up | Vehs/VehsAllVehsLaunchUp.cpp | one-shot |
| playerveh_poptires | Pop Tires Of Every Vehicle | Vehs/VehsPopTires.cpp | one-shot |
| vehs_explode | Explode All Nearby Vehicles | Vehs/VehsExplodeNearby.cpp | one-shot |
| playerveh_killengine | Kill Engine Of Every Vehicle | Vehs/VehsKillEngine.cpp | one-shot |
| vehs_lockdoors | Lock All Vehicles | Vehs/VehsLockAll.cpp | one-shot |
| vehs_nogravity | Vehicles Have No Gravity | Vehs/VehsNoGrav.cpp | 15s |
| vehs_ghost | Invisible Vehicles | Vehs/VehsInvisible.cpp | 20s |
| vehs_honkconstant | All Vehicles Honk | Vehs/VehsAllHorn.cpp | 20s |
| playerveh_repair | Repair All Vehicles | Vehs/VehsRepairAll.cpp | one-shot |
| playerveh_breakdoors | Break Doors Of Every Vehicle | Vehs/VehsBreakDoors.cpp | one-shot |
| vehs_crumble | Crumbling Vehicles | Vehs/VehsCrumble.cpp | 15s |
| playerveh_explode | Detonate Current Vehicle | Vehs/VehsPlayerVehExplode.cpp | 6s |
| vehs_slippery | Slippery Vehicles | Vehs/VehsSlipperyVehs.cpp | 20s |
| vehs_alarmloop | Alarmy Vehicles | Vehs/VehsTriggerAlarm.cpp | 20s |
| veh_30mphlimit | 30MPH Speed Limit | Vehs/Vehs30mphLimit.cpp | 15s |
| notraffic | No Traffic | Vehs/VehsNoTraffic.cpp | 20s |
| vehs_spamdoors | Spammy Vehicle Doors | Vehs/VehsSpamDoors.cpp | 20s |
| vehs_rotall | Flip All Vehicles | Vehs/VehsRotAll.cpp | one-shot |
| playerveh_lock | Lock Player Inside Vehicle | Vehs/VehsPlayerVehLock.cpp | 20s |
| player_forcedcinematiccam | Cinematic Vehicle Cam | Vehs/VehsCinematicCam.cpp | 20s |
| vehs_invincible | All Vehicles Are Invulnerable | Vehs/VehsInvincible.cpp | 20s |
| veh_poptire | Random Tire Popping | Vehs/VehsPopTiresRandom.cpp | 15s |
| playerveh_despawn | Remove Current Vehicle | Vehs/VehsPlayerVehDespawn.cpp | one-shot |
| vehs_cruise_control | Cruise Control | Vehs/VehsCruiseControl.cpp | 15s |
| misc_airstrike | Airstrike Inbound | Misc/MiscAirstrike.cpp | 20s |
| world_blackout | Blackout | Misc/MiscBlackout.cpp | 20s |
| misc_fireworks | Fireworks! | Misc/MiscFireworks.cpp | 20s |
| player_moneydrops | Money Rain | Misc/MiscMoneyRain.cpp | 20s |
| misc_onebullet | One Bullet Mags | Misc/MiscOneShot.cpp | 20s |
| misc_ghost_world | Ghost Town | Misc/MiscGhostWorld.cpp | 20s |
| misc_go_to_jail | Bad Boys | Misc/MiscGoToJail.cpp | one-shot |
| misc_random_waypoint | Set Random Waypoint | Misc/MiscRandomWaypoint.cpp | one-shot |
| misc_nowaypoint | Remove Waypoint | Misc/MiscNoWaypoint.cpp | one-shot |
| invertvelocity | Invert Current Velocity | Misc/MiscInvertVelocity.cpp | one-shot |
| misc_boost_velocity | Speed Boost | Misc/MiscBoostVelocity.cpp | one-shot |
| misc_superstunt | Super Stunt | Misc/MiscSuperStunt.cpp | one-shot |
| misc_rampjam | Ramp Jam | Misc/MiscRampJam.cpp | 20s |
| world_blackhole | Black Hole | Misc/MiscBlackHole.cpp | 15s |
| misc_earthquake | Earthquake | Misc/MiscEarthquake.cpp | 15s |
| meteorrain | Meteor Shower | Misc/MiscMeteorRain.cpp | 20s |
| lowgravity | Low Gravity | Misc/MiscGravityController.cpp | 15s |
| verylowgravity | Very Low Gravity | Misc/MiscGravityController.cpp | 15s |
| insanegravity | Insane Gravity | Misc/MiscGravityController.cpp | 15s |
| no_hud | No HUD | Screen/ScreenNoHUD.cpp | 20s |
| no_radar | No Radar | Screen/ScreenNoRadar.cpp | 20s |
| player_heatvision | Heat Vision | Screen/ScreenHeatVision.cpp | 15s |
| player_nightvision | Night Vision | Screen/ScreenNightVision.cpp | 20s |
| player_binoculars | Binoculars | Screen/ScreenBinoculars.cpp | 15s |
| player_quake_fov | Quake FOV | Screen/ScreenQuakeFOV.cpp | 20s |
| screen_mexico | Is This What Mexico Looks Like? | Screen/ScreenTimecycModifierController.cpp | 20s |
| screen_fog | Extreme Fog | Screen/ScreenTimecycModifierController.cpp | 15s |
| screen_lowrenderdist | Where Did Everything Go? | Screen/ScreenTimecycModifierController.cpp | 15s |
| screen_needglasses | I Need Glasses | Screen/ScreenTimecycModifierController.cpp | 15s |
| timecycle_fuzzy | Static | Screen/ScreenTimecycModifierController.cpp | 15s |
| screen_lsd | LSD | Screen/ScreenTimecycModifierController.cpp | 15s |
| time_morning | Set Time To Morning | Time/TimeController.cpp | one-shot |
| time_evening | Set Time To Evening | Time/TimeController.cpp | one-shot |
| time_night | Set Time To Night | Time/TimeController.cpp | one-shot |
| time_quickday | Timelapse | Time/TimeController.cpp | 20s |
| time_superhot | Superhot | Time/TimeSuperhot.cpp | 20s |
| time_x02 | x0.2 Gamespeed | Time/TimeGameSpeedController.cpp | 15s |
| time_x05 | x0.5 Gamespeed | Time/TimeGameSpeedController.cpp | 15s |
| weather_extrasunny | Extra Sunny Weather | Weather/WeatherController.cpp | one-shot |
| weather_stormy | Stormy Weather | Weather/WeatherController.cpp | one-shot |
| weather_foggy | Foggy Weather | Weather/WeatherController.cpp | one-shot |
| weather_snowy | Snowy Weather | Weather/WeatherController.cpp | one-shot |
| weather_randomizer | Disco Weather | Weather/WeatherController.cpp | 20s |

### Changes inside ported effects

- HESOYAM: heals, armour, repairs, but doesn't add $250k to the `SPx_TOTAL_CASH` stats (that would
  change the save).
- Spawn Angry Chimp: `WEAPON_STONE_HATCHET` is a later DLC weapon; falls back to the hatchet, then the knife.
- Spawn Balla Squad: `virgo2` falls back to `virgo`, `buccaneer`, `emperor`; Balla models that aren't
  in the game fall back to `g_m_y_ballaorig_01`.
- Spawn Juggernaut: skipped if `u_m_y_juggernaut_01` isn't in this build (it came with a later update).
- Scooter Brothers: `faggio` falls back to `faggio2`.
- Bus Bois / Tanks A Lot / Mower Mates / Scooter Brothers: at most 12 peds are put in vehicles per run.
- Set Player Into Closest Vehicle: only considers driveable vehicles.
- Obliterate All Nearby Peds: explosions only (the orbital cannon particles/sound are a 2017 DLC).
- Fireworks!: tries `proj_indep_firework_v2`, then the 2014 `proj_indep_firework`; the bang is a
  grenade explosion (the original's type 38 may not exist in this build). Skipped if neither asset loads.
- Detonate Current Vehicle: the heist DLC beep is replaced with `NAV_UP_DOWN` (frontend sound set).
- Pop Tires / Random Tire Popping: bursts wheel ids 0-5, 45, 47 instead of looping 0-47.
- Lock Camera: `_SET_GAMEPLAY_CAM_RELATIVE_ROTATION` (later) replaced with relative heading/pitch 0.
- 30MPH Speed Limit uses `SET_ENTITY_MAX_SPEED` (the original's `_SET_VEHICLE_MAX_SPEED`); skipped if missing.
- Help My W Key Is Stuck: `SET_CONTROL_VALUE_NEXT_FRAME` (`_SET_CONTROL_NORMAL`) only if this build has it;
  `SIMULATE_PLAYER_INPUT_GAIT` and the disabled controls always apply.
- Remove Waypoint: `SET_WAYPOINT_OFF` (the original's `_DELETE_WAYPOINT`).
- Black Hole: the sphere is a type-28 marker (`_DRAW_SPHERE` is later); no controller rumble.
- Earthquake, Meteor Shower: `Memory::ApplyForceToEntity(CenterOfMass)` replaced with the
  `APPLY_FORCE_TO_ENTITY(_CENTER_OF_MASS)` commands, same arguments. Meteors skip models not in the game.
- Insane Gravity: no `Memory::SetGravityLevel(200)`; only the downward forces and ragdolls on peds.
  Prop forces are dropped (no prop pool). Low / Very Low Gravity use `SET_GRAVITY_LEVEL` as the original.
- x0.2 / x0.5 Gamespeed: time scale only, no audio pitch (that's a hook).
- LSD: `ArenaEMP` (2018 DLC) timecycle replaced with `drug_flying_base`.
- Money Rain: one pickup every 100 ms instead of every frame.
- All Peds Attack Player: each ped is tasked once instead of every frame.
- CreateHostilePed leaves out `SET_PED_CONFIG_FLAG(ped, 281)`, which may be past the 2014 flag list.

## Skipped effects and why

- **Memory/hooks** (the original uses `Memory::` or `Hooks::`): Screen shaders (all of
  `Screen/Shaders/*`), audio pitch/filter (MiscHighPitch, MiscLowPitch, MiscWeirdPitch,
  MiscMuffledAudio), WeatherSnow, MiscNoSky, MiscNoWater, MiscEsp, MiscCocktail, MiscStuffGuns,
  MiscTotalChaos, MiscVehicleRain, MiscWhaleRain, PedsCatGuns, PedsEveryoneWepController,
  PedsGrappleGuns, PedsMinions, PedsNotMenendez, PedsReviveNearby, PedsRiot, PlayerBlimpStrats,
  PlayerFakeDeath, PlayerFlingPlayer, PlayerForcefield, PlayerGravitySphere, PlayerHasGravity,
  PlayerJumpJump, PlayerKickflip, PlayerRagdollOnShot, PlayerTpController, PlayerWeaponGiver,
  ScreenBouncyRadar, ScreenFlipUI, ScreenMaximap, VehsBeyblade, VehsBoostBraking, VehsBouncy,
  VehsBrakeBoosting, VehsColorController, VehsDetachWheel, VehsDisassemble, VehsFullAccel,
  VehsHonkBoosting, VehsJumpy, VehsOneHitKO, VehsSpawner, VehsTiny. Many of these walk the
  vehicle/weapon/ped model lists in memory (`Memory::GetAllVehModels` etc.), patch handling data,
  or block script threads.
- **Meta effects** (`Meta/*`): they change Chaos Mod's own dispatcher (timer speed, voting,
  hide UI, re-invoke); there's no dispatcher to change here.
- **Need the prop pool** (`GetAllProps`, no command returns props one by one usefully):
  MiscJumpyProps, MiscSolidProps, MiscSpinningProps; the other "all entities" effects that ported
  (Ghost Town, Invert Velocity, Speed Boost, Black Hole, Earthquake) skip props.
- **Not ported in this batch** (no blocker found yet; candidates for a next batch, some need later
  DLC models/weapons or long scripted sequences): MiscCloneOnDeath, MiscFakeCrash, MiscFlamethrower,
  MiscFpsLimit, MiscGetTowed, MiscIntenseMusic (Arena War music is a 2018 DLC), MiscLag, MiscLowPoly,
  MiscMidasTouch, MiscNewsTeam, MiscNoPhone, MiscNothing, MiscOilLeaks, MiscPause, MiscPayRespects,
  MiscPortraitMode, MiscQuickSprunkStop, MiscRainbowWeps, MiscRollCredits, MiscSpawnController,
  MiscSpawnOrangeBall, MiscUTurn, MiscWitnessProtection, Peds2xAnimationSpeed, PedsAimbot, PedsBlind,
  PedsBloody, PedsDriveBackwards, PedsDrivebyPlayer, PedsExplosiveCombat, PedsFollowPlayer,
  PedsFrozen, PedsGiveProps, PedsGunsmoke, PedsHeadless, PedsHotCougars, PedsInTheHood,
  PedsIntoRandomVehs, PedsJamesBond, PedsKillerClowns, PedsLooseTrigger, PedsMercenaries,
  PedsMinDamage, PedsNailguns, PedsOHKO, PedsPhones, PedsPropHunt, PedsQuarrelingCouple,
  PedsRagdollOnTouch, PedsReflectiveDamage, PedsSlipperyPeds, PedsSmokeTrails, PedsSpawnAngryAlien,
  PedsSpawnAngryJesus, PedsSpawnAngryJesus2, PedsSpawnAngryJimmy, PedsSpawnBiker,
  PedsSpawnCompanionBrad, PedsSpawnCompanionChimp, PedsSpawnCompanionRandom, PedsSpawnDancingApes,
  PedsSpawnHostileRandom, PedsSpawnImpotentRage, PedsSpawnRoastingLamar, PedsSpawnSpaceRanger
  (`weapon_raycarbine` is a 2018 DLC weapon), PedsSpeechController, PedsStopAndStare, PedsToast,
  PedsTPGuns, PedsTpRandomPedsPlayerVeh, PedsZombies, PlayerAFK (`SET_CONTROL_VALUE_NEXT_FRAME` may
  be missing), PlayerAimbot, PlayerAutopilot, PlayerBees, PlayerClone, PlayerCopyForce,
  PlayerDeadEye, PlayerGTA2, PlayerHacking, PlayerIllegalInnocence, PlayerImTired, PlayerLagCamera,
  PlayerNoMovRandom, PlayerPoor (would zero the save's cash), PlayerRandomStuntJump,
  PlayerRandomVehSeat, PlayerRocket, PlayerSetIntoRandomVeh, PlayerSimeonSays, PlayerTpEverything,
  PlayerTpToEverything, PlayerTpToRandomStore, PlayerVR, PlayerWalkOnWater, PlayerZoomZoomCam,
  ScreenDVDScreensaver, ScreenFlipCamera, ScreenOnDemandCartoon, ScreenRealFirstPerson,
  ScreenSickCam, ScreenSpinCam, VehsEngineMultiplierController, VehsFlyingCar, VehsGTAOTraffic,
  VehsJesusTakeTheWheel, VehsPropModels, VehsRandomTraffic, VehsReplaceVehicle (needs the vehicle
  model list from memory), VehsRepossession, VehsSpawnIESultan, VehsSpeedMin, VehsTirePoppin,
  VehsUpgradeController, VehsWeapons.

## Unsure (check in the test log)

- Commands not in `fn2name.txt` that are used unguarded (so a missing one shows up as `SKIP ...
  missing native NAME`): `ADD_TO_CLOCK_TIME`, `APPLY_FORCE_TO_ENTITY`,
  `APPLY_FORCE_TO_ENTITY_CENTER_OF_MASS`, `IS_VEHICLE_DRIVEABLE`, `SET_ENTITY_ROTATION`
  (plus core entity commands shvdn already uses). Guarded with `native.exists`:
  `SET_CONTROL_VALUE_NEXT_FRAME`, `SET_ENTITY_MAX_SPEED`, `GET_ENTITY_ROLL`,
  `TEST_VERTICAL_PROBE_AGAINST_ALL_WATER`, `SET_DOOR_ALLOWED_TO_BE_BROKEN_OFF`, and the particle
  asset selector (`USE_PARTICLE_FX_ASSET`, then `USE_PARTICLE_FX_ASSET_NEXT_CALL`,
  `SET_PTFX_ASSET_NEXT_CALL`; without one, fireworks only bang).
- Argument lists are PC-era ones; where the 2014 command takes fewer arguments the extras are
  ignored. Signatures I'm least sure of on this build: `DRAW_MARKER` (23 args, two nil texture
  strings), `SET_CAM_PARAMS`, `CREATE_AMBIENT_PICKUP`, `TASK_VEHICLE_MISSION_PED_TARGET`,
  `SET_OBJECT_PHYSICS_PARAMS`, `PLAY_PAIN` (third argument float), `GET_CLOSEST_VEHICLE` flag values
  (70, 0, 127, 23, 2, 4 are all tried).
- Names that might not exist in this build's data: weather `XMAS` / `SNOWLIGHT` / `BLIZZARD`
  (Snowy Weather, Disco Weather), timecycles `trevorspliff`, `prologue_ending_fog`, `Mp_apart_mid`,
  `hud_def_blur`, `Broken_camera_fuzz`, `drug_flying_base`, postfx `DrugsDrivingIn`, props
  `prop_mp_ramp_02/03`, `prop_asteroid_01`.

## Test result

`chaos_test.lua` (alone, `--gtav_scripts_test=true`) on macOS, Metal renderer, with the 360 DLC
installed: 114 passed, 0 failed, 2 skipped. The skips are effects whose models aren't in the 360
game (`u_m_y_juggernaut_01`, `a_c_cat_01`). Without the DLC, Fireworks! also skips (no firework
particle asset).
