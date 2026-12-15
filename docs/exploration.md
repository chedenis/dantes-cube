# Exploration items: maps, compass, clock, spyglass

Workstream P of the parity plan. Four items help players find their way:

![Map, compass, clock and spyglass in game](images/exploration.jpg)

| Item | Recipe (workbench) | What it does while selected in the hotbar |
| --- | --- | --- |
| Paper | 3 plant fibre → 2 paper at a workbench (also 3 bamboo → 3 by hand, from enchanting) | Material for maps and books. |
| Compass | 4 iron ingot + copper ingot | A dial above the hotbar; the needle points at your home (your bed, else the world spawn), with the distance. |
| Clock | 4 gold ingot + copper ingot | A dial whose face turns with the day (sun and moon go round, the sky colour of the hour at the top) and the time, 06:00 at sunrise. |
| Map | 8 paper + compass | A parchment map in the top right, north up, centred on you (the arrow), with your home marked. Use (right click / right trigger) cycles the scale: 1, 2, 4, 8 blocks a pixel. |
| Spyglass | 2 copper ingot + glass | Hold Use to zoom in 4x with a round vignette; looking around slows to match. |

The engine finds the items through the `[exploration]` section of
`content.dcc` (`map = map`, `compass = compass`, ...), never by hard-coded name.

## One shared world map

Design call (2026-12-14): the world has **one map**, not one per map item.
Every player who carries a map anywhere in their inventory fills it in, and
everyone holding a map sees all of it. That suits co-op and split screen,
and needs no per-item data.

* **Server** (`Sim::Impl::tickMap`): around each map carrier the sim surveys
  the columns within `SimConfig::mapRadius` (64 m) in rows, a full sweep every
  `mapSweepSeconds` (2 s). `world::surveyColumn` looks down from 96 m above the
  player's feet to 128 m below and records the first block that is not air or
  a cross plant, and its height. A column whose top scanned voxel is already
  solid is skipped, so going underground does not paint caves over the surface.
* **Storage** (`dc/world/map.hpp`): `MapStore` keeps 32×32-column tiles (one
  chunk footprint) with a revision each. It is saved as `map.dcm` beside the
  regions (run-length coded tiles).
* **Replication**: the replicator sends each client the tiles under chunks it
  holds when they are new to it or have a newer revision (16 a tick at most,
  checked every 10 ticks once caught up). Clients keep tiles after the chunks
  unload, so the map remembers where you have been. `PlayerHome` (bed or world
  spawn) goes to each player's own client when it changes. Protocol 12.
* **Client** (`game/client/explore_hud.*`): `MapPalette` gives each block its
  top-face texture layer and the texture set's default tint for greyscale
  layers (grass, leaves); fluids are a flat colour. Each map pixel draws one
  spot of that texture, shaded by height against its northern neighbour
  (higher lighter, lower darker). Runs of equal pixels in a row are one UI quad
  (about 2,000 quads for a 128-pixel map; 64 pixels in split screen).

## Follow-ups

* The compass points at the bed once beds land (workstream E, `PlayerInfo::hasBed`); until then, at the world spawn.
* Other players are not drawn on the map yet (the client does not expose remote players to the HUD).
* Item frames / wall maps are not done.

## Tools

* `dc_explore_shot [--out DIR] [--size WxH] [--seed N] [--time T]`: plays a short
  scripted walk with the four items on generated terrain and writes `map.png`,
  `map_scale2.png`, `compass.png`, `clock.png` and `spyglass.png`.
* `tools/texgen/make_exploration_art.py` draws the five icons (painted 128 px and
  32 px) and registers them in `textures.json` and `painted.json` (idempotent).
* Benchmarks: `BM_MapSurveyRow`, `BM_MapPanelFrame` (`benchmarks/map_bench.cpp`).
