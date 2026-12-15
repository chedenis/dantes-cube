# Fluids: water, lava, oceans and swimming

## Blocks
Fluid level lives in the block id, so chunks, saves, replication and meshing
need nothing new. `dc/world/fluid.hpp` registers and finds them:

| block | level | notes |
|---|---|---|
| `water`, `lava` | source (8) | top drawn at 7/8 |
| `water_falling`, `lava_falling` | full | a falling column |
| `water_1`..`water_7`, `lava_1`..`lava_3` | flowing | 7 = strongest |
| `seaweed`, `coral_fan_*` | waterlogged | water for physics and flow, a permanent source; breaking one leaves water |

`BlockInfo::fluid / fluidLevel / fluidSource` describe each. A *pure* fluid
(`isPureFluid`) has no hardness: rays pass through it, you can place blocks
into it, and you can't break it.

## Flow (server only, `engine/sim/src/fluid_sim.*`)
Minecraft-like and deterministic. Only cells near a change cost anything:
an edit, a flow step or a chunk load wakes the cell and its six neighbours,
due `kWaterFlowTicks` (5) or `kLavaFlowTicks` (30) ticks later. Each sim
tick steps at most `SimConfig::fluidUpdatesPerTick` (4096) due cells in a
fixed order; the rest wait. Results go out as ordinary `BlockEdit`s
(cause `kInvalidPlayer`), so clients never simulate fluids.

- Falls first; on support spreads one level weaker toward the nearest drop
  within 4 voxels (lava 2), else in all four directions. Water reaches 7,
  lava 3.
- Flowing cells re-derive their level from the strongest neighbour and dry
  up when nothing feeds them.
- Two water sources beside a flowing cell on support make it a source.
- Lava touching water: source becomes obsidian, flowing becomes cobblestone;
  lava flowing into water makes stone.
- A neighbour in an unloaded chunk: the cell retries every 20 ticks.
- Worldgen water is still. On chunk load, at most 8 chunks a tick are
  scanned for fluid that touches open space (a cave you dug into the sea).

## World generation (`engine/worldgen/src/water.cpp`)
- Ocean: open terrain below `seaLevel` fills with water; sand, gravel and
  clay floors; no shallow caves under or beside the sea (they would drain it).
- Lakes: natural bowls on an 80 m grid, filled to one below the lowest rim.
  Higher ground in the bowl and 3 m round it is cut down to a bank one block
  above the water (cave air under it filled), so every lake can be climbed
  out of on any side.
- Lava pools: small surface pools (never within 64 m of spawn) and cave
  floor pools between 20 m below sea level and 24 m above the hell crust;
  hell keeps its own lava lakes (see [hell.md](hell.md)).
- Sea life: seaweed in 2..12 m of water, coral reefs (blocks plus fans in
  four colours) in warm 64 m cells.
- `GeneratorParams::lakeDensity / lavaPoolDensity / seaweedDensity /
  coralDensity` (0 turns each off).

## Swimming (`engine/world/src/swim.*`)
- Immersion samples feet, waist and eyes; `submersion` measures how deep the
  feet are under the surface above them. Under 0.6 m: wading (0.8x, 0.5x in
  lava). Deeper: swimming at 2.6 m/s with water drag; jump to rise, crouch to
  dive. Lava is 0.45x as fast and has no buoyancy.
- Floating is a damped spring, not a mode switch: vertical speed eases toward
  3 m/s per metre away from the float depth (1.15 m, head and shoulders out;
  0.85 m while holding jump). Entering, falling in or holding jump never
  bounces the player out of the water (test `EnteringTheWaterNeverHops`).
- Swimming or wading into a bank climbs out (one hop, just high enough), with
  W alone or with jump, straight on or at an angle. The bank's top is
  measured from the waterline: from a block under the surface (a lip below a
  floating swimmer) to one block above it, checked across every column the
  player's face touches. Taller walls give no boost, so holding jump never
  climbs walls. `Shore.PlayersCanAlwaysLeaveGeneratedWater` sweeps generated
  sea shores and lakes (about 18,000 walk-outs) and requires all of them to
  reach dry land.
- Spawn: the home town's plaza at the origin when it is dry and level, else
  the nearest flat, dry spot above sea level.
- Breath (`PlayerInfo::breath`, `kMaxBreathTicks` = 10 s) drains while the
  eyes are under water and refills in one second. At zero you take 1 damage
  a second; lava does 2 damage every half second.
- Damage goes through `Sim::damagePlayer` (`DamageCause::Drown / Lava`);
  dying refills breath. `EntityState::breath` = breath * 255 / kMaxBreathTicks. The HUD shows it as ten air bubbles over the food bar while it is not full.

## Rendering
- `MeshData::translucentVertices`: fluid surfaces with corner heights in
  eighths (`PackedVertex::makeFine`), averaged across neighbours so flowing
  water slopes. Inner faces are culled; tops are culled under the same fluid.
- The renderer draws them after opaque chunks, sorted back to front, blended,
  without depth writes (`chunk_fluid.frag`).
- `View::fogColor / fogDistance`: the client sets underwater fog (deep blue,
  24 m) and lava fog (orange, 2 m) when the camera is inside a fluid. Shaders
  apply it after the depth-band fog (`applyMedium`, `GpuView::medium`), and the
  sky pass turns into the fog colour.
- Fluid quads carry no baked light yet (same as cube quads until the mesher's
  light bake lands): they use full sky light.

## Content
- Seaweed and coral are `[natural]` in content.dcc; every fluid level is
  `[unobtainable]` (no buckets yet). Fish (creatures module) spawn in any
  `water*` / seaweed / coral fan voxel, reef fish near coral.

## Tools
`dc_fluid_shot` renders a fluid scene offscreen:
`dc_fluid_shot --find ocean|reef|lake|lava|cavelava [--under] --out shot.png`,
or `--pour X,Y,Z,water --ticks 300` to watch flow.
