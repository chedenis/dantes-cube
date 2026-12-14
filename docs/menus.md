# Menus, world settings and player settings

The game opens on the title menu when it runs in a window and no direct-start
flag (`--players`, `--world`, `--seed`, `--connect`, `--host`, `--autopilot`,
`--agent`, ...) is given. `--menu` forces the menu even with those flags.

## Screens

- **Title**: Singleplayer, Multiplayer, Settings, Quit.
- **Worlds** (`saves/`): every world folder with `world.dcw` or an older
  `world.meta`, newest first. Play, Host (from Multiplayer), New World, Delete
  (asks to confirm; only deletes direct children of the saves folder).
- **Create world**: name, seed (number or words; empty = random; the dice
  rolls one), game mode (survival/creative), biomes, towns, creatures, plants,
  and generator sliders (hills, mountains, caves, ores, lakes, lava pools,
  coral reefs). Stored in `<world>/world.dcw` and used on every load.
- **Join**: server address (remembered), Join, or Host a World.
- **Settings**: Graphics (fullscreen, vsync, render distance, FOV, GUI scale,
  HUD, camera), Audio (volumes, not wired to sound yet), Controls (mouse and
  stick sensitivity, invert Y, dead zone, rebinding every action for keyboard
  and controller; duplicates are marked with `!`), Players (name, split-screen
  player count). Saved to `saves/settings.cfg` as `key = value` lines.
- **Pause** (Esc / Start): Resume, Settings, Save & Quit to Title. Single
  player stops the simulation while paused; online games keep running.
- **Loading** and **message** screens (e.g. a lost connection).

## Input

Both ways work at once and the look follows the last device used:
mouse hovers and clicks (wheel scrolls lists); keyboard arrows/Enter/Esc;
controller d-pad or stick moves focus geometrically, A confirms, B goes back,
X is the alternate action (delete, clear a binding), LB/RB switch tabs. Text
fields take typing, or open an on-screen keyboard for a controller.

## Code

- `game/client/menu_ui.*`: immediate-mode widget kit drawn with the renderer
  UI pass (`render::UiQuad`), focus navigation, scrolling, on-screen keyboard.
- `game/client/menus.*`: the screens; returns `MenuRequest`s that `main.cpp`
  turns into sessions (start, join, host, save & quit).
- `game/client/settings.*`, `game/client/worlds.*`: settings file and world
  list/options; tests in `tests/menus_test.cpp` (including a GPU render of
  every screen to `/tmp/dc_menus`).
- Known gap: the client's climate tint assumes default generator parameters, so
  biome size is not offered as a world setting yet.
