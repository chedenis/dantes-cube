# Day and night

Workstream G of the parity plan: a day/night cycle and night monsters.
Weather comes later.

## Clock

* `dc/world/day_cycle.hpp` holds the shared maths. Time of day is a fraction
  of a day: 0 sunrise, 0.25 noon, 0.5 sunset, 0.75 midnight (HUD clock: 06:00,
  12:00, 18:00, 00:00). Day and night are the same length; twilight blends
  them over `kTwilight` (4% of a day) either side of sunrise and sunset.
* The server owns a tick clock, `Sim::dayClock()`, advanced once per tick.
  A day is `SimConfig::dayLengthSeconds` long (default 1200 s, 20 minutes, as
  in Minecraft). `0` turns the cycle off: always the fixed afternoon (tools
  and tests that want the old look).
* New worlds start just after sunrise (`startTimeOfDay`). The clock is saved
  in `world.meta` (the 4 bytes after the game tick, which older saves left
  as 0, so an old world loads at sunrise).
* `/time set <day|noon|dusk|night|midnight|dawn|ticks>`, `/time add <ticks>`,
  `/time query` (a cheat command, registered on `Sim::commands()`).
  `GameRules::doDaylightCycle = false` stops the clock.
* `Sim::setTimeOfDay(t)` only moves the clock forward to the next time it
  reads `t`, so `dayNumber()` keeps counting. Beds (skip to morning) and the
  `/time` command use it.
* Every `ServerUpdate` carries `dayClock` and `dayLength` (protocol 9);
  `ClientWorld::dayClock()/dayLength()` hold the latest.

## Looks

* `render::View::timeOfDay` (negative = no cycle). The renderer applies
  `applyTimeOfDay` on top of the depth band: near the surface the plain blue
  sky goes through a warm dusk glow to a storybook navy, daylight on blocks
  drops to a cool moonlight at a fifth of noon, and dawn reverses it. The
  effect fades out by the shallows band, so caves look the same day and night.
* Torches and lava are unchanged at night, so they stand out.
* No sun or moon disk (Ches wants the plain sky); the sun direction moves
  anyway for anything that uses it later.
* The HUD's second line shows `day N HH:MM` and `(dusk)`, `(night)`, `(dawn)`.

## Night monsters

* Spawn rules gained `SpawnRule::maxLight` and `nightOnly`. A spot's light is
  the brighter of sky light (15 by day, 4 at night under open sky; 0 under a
  roof) and block light from emitters within 8 blocks (emission minus
  Manhattan distance; walls are ignored, so it errs towards bright). Monsters
  use `maxLight = 7`: a torch every few blocks keeps an area safe. This also
  applies to the cave monsters (gloomling, bone knight) now; hell's ash imps
  ignore light.
* Surface night monsters (`nightOnly`, Surface stratum, any biome), in the
  shared Monster cap of 8 per player:
  * **shade**: a hooded wisp of dusk with glowing eyes; slow, 20 health,
    hits for 3. `DaylightReaction::Burn`: takes 1 fire damage a second under
    open sky in daylight; shade or water saves it.
  * **bramble hound**: a quick hound of thorns and moss in packs of 2-3,
    12 health, hits for 2. `DaylightReaction::Fade`: after dawn each one more
    than 24 m from every player vanishes after about 20 s.
* Loot: shades drop coal, bone and rarely iron; hounds drop plant fibre and sticks.

## Trying it

* `dantes_cube --time night` (or `dawn`, `noon`, `dusk`, `midnight`, `0..1`).
* `dc_demo_capture --towns --hud --time 0.75` for offscreen shots;
  `--day-length 60` makes a short day to watch dusk fall.
