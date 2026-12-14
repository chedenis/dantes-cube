# Surface towns

`game::TownPass` (`game/content/towns/`) is a `worldgen::FeaturePass` that
builds towns on the surface. It is game content, headless (core, world and
worldgen only), and reaches the server through `SimConfig::featurePasses`.
Add it after any vegetation pass, so towns clear trees off their plots.

## Sites

* The world is cut into 768 m cells; a cell holds at most one town (45% of
  cells try). Up to 12 candidate centres per cell are tried; the first with a
  dry plaza and ground within 16 m of the plaza height over the town wins.
  Centres stay 72 m clear of the cell edges, so towns never overlap and a chunk
  only ever asks the cells under it.
* The home town is always at the origin, with its plaza at
  `max(surfaceHeight(0, 0), seaLevel + 1)`: dry and level, so the spawn lands
  on the plaza (the origin is often on the shore).
* Everything is a pure function of the seed and the cell. A town is planned
  once (about 13 ms, mostly terrain sampling), cached, and stamped into each
  chunk it touches (about 25 us per chunk), so it comes out whole whichever
  chunk is generated first. `Towns.ChunksMatchWhateverOrderTheyAreGenerated`
  checks this.

## Styles and sizes

| Style | Where | Look |
| --- | --- | --- |
| Timber village (or hamlet) | anywhere, always the home town | plaster and timber frames, thatch (about a third of houses get wood shingles), flowers, red and white market awnings |
| Fortress town | anywhere | stone bricks, red clay tiles, blue awnings, a ring wall with gates |
| Blackwood hamlet | only 1,500 m or more from spawn | dark planks, slate, soul lanterns, bare trees |

The overworld stays cheerful near the start and gets gloomier further out,
then darker again underground.

## Layout

A flat disc at the plaza height, blending linearly back into the hills over
14-16 m. A cobbled plaza with a well (the centre column stays open for the
spawn), market stalls, benches and lamp posts. Straight roads run out in three
or four directions past the edge, plus a ring lane in villages and towns.
Houses line the roads and the ring, facing them; gardens and trees fill gaps.
The church (bell tower) or chapel (bell cote) closes one road, facing the plaza.

Under every church a stairwell runs 12 m down from beside the altar into a
crypt, where a sealed gate of obsidian round hellrock waits: the way down
toward hell for later quests. `TownInfo::cellarEntrance` and `cryptGate`
give both positions.

## Names and signs

Each town has a name (`TownInfo::name`) and a "Welcome to <name>" sign where
each road leaves the plaza; see [signs.md](signs.md#towns).

## Blocks

Templates are made of roles (wall, roof, light, ...). Each style maps roles to
block names and falls back to blocks that exist, so towns work with any
registry: town blocks (`stone_bricks`, `thatch`, `clay_tiles`, `lantern`, ...),
shaped blocks (`<material>_stairs[_east|_south|_west]`, `ladder_*`,
`<wood>_fence`) and plants are used as soon as they are registered.

## Points of interest

`TownPass::townsNear(generator, xz, radius)` returns `TownInfo` with the
centre, style, radius and `pois`: the well, market stalls, every front door
(one per house, a villager's home), the church door, benches and lamp posts.
Each `pos` is an air voxel to stand in.

## Tools

`town_map --town I --out map.png` writes a top-down map of the I-th town
nearest the origin (`--list 1` prints them all). `benchmarks/towns_bench.cpp`
covers stamping, the no-town fast path and planning.

## Screenshots

Rendered with the Vulkan renderer and the town textures (#13), seed 1.

![Timber village](images/towns/timber_aerial.jpg)
![Fortress town](images/towns/fortress_aerial.jpg)
![Blackwood hamlet](images/towns/blackwood_aerial.jpg)
![Market and well](images/towns/timber_street.jpg)
![Crypt gate](images/towns/timber_crypt.jpg)
![town_map output: timber village, fortress town, blackwood hamlet](images/towns/town_maps.jpg)
