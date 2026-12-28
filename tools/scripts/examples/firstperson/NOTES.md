# First person

The view from the hero's eyes. The Xbox 360 game has none: only sniper scopes look from the hero's eyes there. Written
for this project; no other mod's code is in it. GPL-3.0.

Install: copy the `firstperson` folder into `scripts/`. Hold **Minus** to switch the view on and off, or use the mod's menu
(L + R + Minus, the Mods tab). The menu is in Russian, Chinese or English, by the game's language.

- **On foot:** the right stick turns the view. The hero turns after it when he stands still. Looking down shows his own
  arms, clothes and shoes.
- **In vehicles:** the view looks ahead from the seat and leans with a motorcycle. The right stick looks around and lets go
  back ahead; pressing it looks behind.
- **Minus:** a short press still changes the game's camera. A longer one belongs to the mod: the game's interaction menu
  does not open. To have that menu, choose another button in the mod's menu.
- **Menu:** the view, on foot and in vehicles separately, the field of view (45-85), what switches it.

## Aiming

The game works out a shot from the camera that draws the picture: `SET_CAM_AFFECTS_AIMING` hands that to this mod's camera,
so a shot goes to the middle of the screen by the game's own code. Nothing about the shot is changed here. Measured from the
middle of the screen: 0.00 degrees on foot at 3.5, 18.5 and 58.5 m (11 shots), 0.29 on average and 0.66 at most from a car
(12 pistol shots, the game's own spread).

The game hides its aiming point while a script's camera draws, so the mod draws one in the same place while aiming: white,
red over a living person.

## When the game keeps its camera

Sniper scopes, cutscenes, switching heroes, the phone, death, arrest, ladders and climbing, swimming, parachutes, cover,
falls, the tank, the cinematic camera and any other script's camera. The view comes back by itself after them.

## Known

- While the hero walks and the right stick is let go, the view levels itself, as the game's own camera does.
- Looking far down or up moves the camera up to 12 cm further ahead, or the hero's face shows from inside.
- The view follows the stick one frame later than the game's own camera: a script reads the look before the game turns it.
