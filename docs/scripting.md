# Lua mods

The port runs mods written in Lua 5.4. They call the game's own script commands, as ScriptHook V mods do on PC.

## Install and use

1. Make a folder `scripts` next to the NRO: `sd:/switch/gtav-nx/scripts`.
2. Put mods in it: a folder with `main.lua`, or one file `name.lua`. The examples are in `tools/scripts/examples`:
   copy a whole folder, for instance `speedo`.
3. Start the game and load a save. Press **L + R + Minus** and open the **Mods** tab. It is there only when the
   folder has a mod in it.

The tab has one line for each mod, with its state on the right: **On**, **Off**, **Error**, **Crashed**, or **Waiting**
for another mod it needs. The buttons of the chosen line are at the bottom:

- **Left** or **Right** turns the mod on or off. This is remembered.
- **Confirm** opens the mod's own menu in the game. For a mod that is off it turns it on, for one that stopped with an
  error it starts it again.
- **X** gives the mod's menu buttons of its own in the game: hold L or R and press the D-pad. X again removes them, back
  cancels. None are set at first. Buttons another mod had move to this one. The game does not see that press of the D-pad.
- **Reload the mods folder**, the last line, reads the folder again after you changed files in it. A mod the game crashed
  in stays off.

In a mod's menu the D-pad chooses and changes, held it goes on. The back button returns to the tab when the menu was
opened from it.

With the game paused, the tab says so: what you chose happens when you leave the pause.

Confirm and back are the same buttons as in the game's menus, set by **Button layout** in the pause menu:

| Button layout | Confirm | Back |
|---|---|---|
| Nintendo | A | B |
| Xbox (Switch menus) | A | B |
| Xbox | B | A |

To run without mods, remove the folder or set `gtav_mods = false` in `gtav.toml`. Without the folder nothing is started.

A mod with an error stops, the others go on, and the tab shows the whole error for its author. If the game crashes inside
a command a mod called, that mod is off at the next start. Turn it on again on the tab.

A mod that changes the game marks the session as cheated, as the Cheats tab does. A mod that only draws, reads, moves the
camera or turns the hero where the camera looks does not.

In GTA Online all mods and cheats are off. The mods stop on the way in and start again when you are back in the story;
the ones you turned off stay off.

## The first mod

`scripts/hello.lua`:

```lua
local Menu = require("menu")
local main = Menu.new("Hello")

main:Action("Spawn a car", function()
  local model = joaat("adder")
  N.REQUEST_MODEL(model)
  while not Nb.HAS_MODEL_LOADED(model) do wait(0) end
  local x, y, z = Nv.GET_ENTITY_COORDS(N.PLAYER_PED_ID(), true)
  N.CREATE_VEHICLE(model, x + 3.0, y, z, 0.0, false, false)
  N.SET_MODEL_AS_NO_LONGER_NEEDED(model)
end)

function tick() Menu.Update(nil, main) end
```

The file runs once from top to bottom, then `tick()` runs every frame. `wait(ms)` lets the game go on, `wait(0)` until
the next frame. A mod that runs for a second without `wait()` is stopped.

## What a mod can call

| | |
|---|---|
| `N.NAME(...)`, `Nf`, `Nb`, `Nv`, `Ns` | A game command that returns an integer, a float, a boolean, `x, y, z` or text. `PLAYER.NAME(...)` and the other ScriptHook V groups work too |
| `native.ref(value)` | A place for a result the command writes: `ref:int()`, `ref:float()`, `ref:bool()`, `ref:vec()` |
| `pad.down("A")`, `pad.pressed`, `pad.released`, `pad.stick("left")`, `pad.trigger("right")` | The controller, by Xbox names: `"A"` is the button the game takes for A |
| `pad.hide("Back")` | The game does not see this button until it is let go; the mods do. Not for the triggers |
| `pad.pressed("accept")`, `pad.pressed("cancel")` | The buttons that confirm and go back in the game's menus. Use these in a menu of your own, not `"A"` and `"B"` |
| `pad.name("accept")`, `pad.name("X")` | What is printed on that button, for a hint on the screen: `A`, `B`, `ZL`, `+`. Follows the button layout |
| `storage.get(key, default)`, `storage.set(key, value)` | Settings kept between sessions |
| `world.peds()`, `world.vehicles()`, `world.objects()` | Everything near the player |
| `game.time()`, `game.frame()`, `game.script()` | Milliseconds, the frame, the game's script the mods run inside |
| `game.language()` | The language of the menus: `en`, `fr`, `de`, `it`, `es`, `pl`, `ru`, `pt`, `ja`, `ko` or `zh` |
| `game.open_mods()` | Opens the Mods tab |
| `game.mods()` | All mods: `id`, `title`, `version`, `status`, `error`, and `ms`, the time each takes a frame |
| `log(...)`, `joaat(name)`, `require(name)` | The log, a name's hash, a library |
| `function on_stop()` | Runs when the mod is turned off, reloaded, fails or stops for GTA Online: undo what would stay |

Write numbers the command takes as floats with a dot: `3.0`, not `3`.

Libraries in the game: `menu`, `shvdn` (ScriptHook V .NET style), `query`, `events`, `ui`. A mod's own go in its `lib`
folder. `mod.ini` beside `main.lua` may give `name`, `version`, `author`, `description` and `requires`.

A mod that uses `game.language`, `game.open_mods` or `pad.hide` says `api = 3` there: an older version of the port then
asks for a newer one.

The tab shows `name` and `description`. Say in the description what the mod does and how to start it. `name.ru`,
`description.ru` and the like give them in another language, by the codes of `game.language()`.

Files, programs and the network are closed to mods. So are the commands for Rockstar's services, the cloud, invites and
sessions, and those that stop the game's own scripts.

All mods together may take 16 MB (`gtav_mods_memory_mb`).

From [gtav-recomp](https://github.com/andrewnakas/gtav-recomp)'s Lua host by pm-rxtech, GPL-3.0. Mods written for it run
here, but there is no keyboard, mouse or `sound` library.
