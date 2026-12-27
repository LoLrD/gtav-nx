# Mods Trainer

An original trainer written for this project, as an example of a bigger menu-driven mod: nested
menus, lists, toggles saved with `storage`, and the controller support every `menu.lua` menu gets.

Install: copy the `trainer` folder into `scripts/`. The menu opens from
the port's Mods tab (L + R + Minus).

- **Player:** heal, armour, clear or set the wanted level; invincible, never wanted, fast run and
  swim, super jump, silent (toggles, saved).
- **Weapons:** every weapon the game has, DLC included when installed (names the game doesn't know
  are skipped with `IS_WEAPON_VALID`); remove all; infinite ammo.
- **Vehicles:** spawn by category, with DLC models listed and skipped when missing; spawn inside;
  repair, clean, flip, paint, plate; invincible vehicle, engine kept running, stay on bikes.
- **Teleport:** to the map waypoint or to landmarks, finding the ground under the point.
- **World:** time, freeze time, weather, slow motion, hide the HUD.

`trainer_test.lua` drives the menu with keys and checks each action: health and armour, toggles,
every valid weapon given, a spawned car with the player in it, repair, paint, plate, a teleport
that lands on the ground, the clock. Run it alone with `--gtav_scripts_test=true`.
