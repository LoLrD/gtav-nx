# Pursuit

An original police-chase mod written for this project. It adds to the game's own police instead of
replacing them.

Install: copy the `pursuit` folder into `scripts/`. The menu opens from
the port's Mods tab (L + R + Minus). Every feature can be turned off there
(saved).

- **Tougher police:** every 2 s, police near you (cops, SWAT, army) get armour, accuracy and a
  better gun for the current wanted level.
- **Spike strips** (2+ stars, at most every 25 s): laid across the road about 140 m ahead when you
  drive fast; they burst the tyres of a car that rolls over them, and go after a minute.
- **Roadblocks** (3+ stars, at most every 40 s): a police car across the road ahead with two armed
  officers behind it, released when the chase ends.
- **Surrender** (1-2 stars): on foot, standing still, with police within 30 m, hold L. Hands up; when
  an officer reaches you (or after 6 s) the wanted level is cleared and a fine of $500 a star is
  taken from the character's cash.
- **Chase HUD and summary:** time and top speed while wanted; a summary notification at the end.

Road points come from `GET_CLOSEST_VEHICLE_NODE_WITH_HEADING` and are kept only when the node is
within 40 m of the point asked for (see docs/SCRIPTING.md on node searches).

`pursuit_test.lua` checks the wanted level from the menu, the chase starting and ending, a cop
upgraded for 2 stars, a spike strip bursting a car's tyres, a roadblock with armed officers, the
summary, and surrender clearing the wanted level. Run it alone with `--gtav_scripts_test=true`.
