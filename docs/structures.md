# Structures: dungeons, mineshafts, ruins, catacombs, shipwrecks (workstream M, Phase 2)

Things to find while digging and wandering, each with loot, most with a
monster spawner. Hell fortresses and the final boss arena are Phase 4.

| Structure | Where | Spawner | Chests |
| --- | --- | --- | --- |
| Dungeon | stone and deep strata, at least 16 m under the ground, roughly one per 48 x 32 x 48 m cell in three | gloomling (stone); bone knight 70% (deep) | 1-2 against the walls: `dungeon_chest` / `deep_dungeon_chest` |
| Mineshaft | stone stratum, 32+ m down, at most one per 384 x 384 m, half of the cells | gloomling in one corridor (60%) | in wall alcoves, 1 in 4 corridors: `mineshaft_chest` |
| Ruin | dry, gentle surface away from towns and water, at most one per 224 x 224 m, 40% of cells | gloomling in the cellar (30% of cellars) | 1 inside: `ruin_chest`; half have a ladder down to a cellar with `ruin_cellar_chest` |
| Catacomb | behind every town's sealed crypt gate (obsidian: needs a garnet pickaxe) | bone knight in the burial hall | 1-2 at the far end: `crypt_chest` |
| Shipwreck | flat ocean floor 7+ m under the sea, away from towns and lakes, at most one per 160 x 160 m, 70% of cells | none | `shipwreck_supply_chest` in the hold; `shipwreck_treasure_chest` (and half the time `shipwreck_map_chest`) in the stern cabin |

![Dungeon](images/structures/dungeon.jpg)
![Catacomb](images/structures/catacomb.jpg)
![Mineshaft](images/structures/mineshaft.jpg)
![Ruin](images/structures/ruin.jpg)

## Shapes

* **Dungeon**: interior 5 or 7 metres square, 4 high. The shell (cobblestone
  and mossy cobblestone; stone bricks with cracked and mossy ones in the deep)
  only replaces rock, so a cave that crosses the room leaves an opening. The
  floor is laid even over a cave. Fluids in the shell become wall.
* **Mineshaft**: an 11 x 11 dirt-floored hub, 5 high; corridors 3 wide and 3
  high branch from it up to 5 deep (straight on, left, right, or a 5 x 5
  crossing with three exits), at most 28 segments, all within 88 m of the hub.
  Oak fence posts and a plank beam every 4 m; plank bridges where a corridor
  crosses a cave. No rails (carts are Phase 3, skipped).
* **Ruin**: broken stone-brick walls (sandstone in deserts and badlands) 7-11 m
  across, tallest at the corners, a doorway on one side, a cobble and gravel
  floor; trees keep off it (`worldReservedGround`). Cellar: 5 x 5 x 3 under the
  floor, down a ladder on its north wall.
* **Catacomb**: from the crypt gate a corridor runs 10 m straight on (away
  from the cellar stairs), then a 9 x 9 burial hall, 4 high, with four pillars;
  crypt bricks with bones in the walls and flagstone floors. The gate itself is
  untouched. Where the straight hall would lie within 24 m of the town centre
  (under the plaza, where players spawn and dig down), the corridor turns left
  or right after 5 m and runs 16 m to the side, so a shaft from spawn misses
  the hall and its spawner by 25 m or more.
* **Shipwreck**: a wooden ship 19-25 m long and 7 wide, sunk a metre into the
  sand along one axis: a keel, round bilge, pointed bow with a bowsprit, flat
  transom, a fence rail along the gunwale with gaps, a deck with a hatch into
  the flooded hold, oak and pine planks rotted through here and there.
  * Hold: forward, the cargo hold with barrels stacked along the sides and the
    supply chest; aft, a plank bulkhead with a door into the crew's quarters
    (two bunks, a red carpet, a lantern, a barrel).
  * Stern cabin (5 x 5, 3 high), when the sea is 11+ m deep over the keel: its
    door faces the bow; inside, the captain's bunk, a chart table, a two-high
    bookshelf, a lantern, a carpet, a painting of the sea on the back wall,
    the captain's chest and half the time the navigator's. On its roof, a
    railed quarterdeck with the ship's bell. Without a cabin the captain's
    chest lies in the crew's quarters.
  * The pine mast stands (with a torn white sail and a yard when tall) or lies
    broken across the sea floor (30%); a third of the ships are broken in two
    amidships; one to four barrels spilled on the sea floor nearby.
  * Doors are `ship_door` / `ship_door_top`: thin panels that stand open
    against one side of the doorway, swollen stuck (never solid, not
    climbable, only found in wrecks, break into a plank). Working doors that
    open and close are a separate feature.
  * Everything the ship fills with water stays below the sea's surface, so
    nothing spills; only the mast may break the waves.
    `dc_biome_shot --structure shipwreck` frames the nearest one and logs its
    bounds and chests.

## Spawners

`spawner_gloomling`, `spawner_bone_knight`, `spawner_ash_imp` (the last is for
Phase 4 hell fortresses): a dark iron cage with a dim swirl in the creature's
colour (no light). Any pickaxe breaks one; it drops nothing and is never an
item. Rules (`dc/sim/structures.hpp`, Minecraft-like):

* active while a player is within 16 m; first burst 2 s after it wakes, then
  every 10-40 s;
* 1-4 creatures on free floor up to 4 m away (and 1 m up or down), never more
  than 6 of that creature within 9 m;
* a spot lit above 11 by blocks is skipped (light = emission minus the
  Manhattan distance, walls ignored), so torches around it shut it off;
* off in Peaceful and with `doMobSpawning` off; breaking it stops it for good.

## Loot

Each chest names a `[loot <table>]` section in `game/assets/data/content.dcc`
(same format as creature loot: every line rolls on its own). The sim rolls it
when the chest's chunk is first generated, seeded by the world seed and the
voxel, and scatters the stacks over random slots. Filled voxels are remembered
in `<world>/structures.dcs`, so a chest a player emptied stays empty even when
its (unedited, unsaved) chunk is generated again.

Every table also holds a few potions and enchanted books (deeper and older
places more of both; crypts most). A rolled `enchanted_book` is a plain book
put through a full table's offers (15 bookshelves, a random one of the three),
so it always carries an enchantment.

## Code

* `game/content/structures/`: `StructurePass` (planning is pure per grid
  cell; `apply` stamps each plan's boxes clipped to the chunk, chests and
  spawners last), `structureChestSource`, `spawnerRules`, `worldReservedGround`.
* `game/content/structure_blocks.*`: the spawner blocks (registered last).
* `engine/sim/src/structure_sim.*`: loot filling, spawner index (chunks are
  scanned on load) and spawner tick.
* Create World has a "Dungeons" toggle (`structures` in `world.dcw`).
* Art: `tools/texgen/make_structure_art.py`. Shots:
  `dc_biome_shot --seed 0xC0FFEE --structure dungeon|mineshaft|ruin|catacomb`.
* Tests: `tests/structures_test.cpp`; benchmark: `benchmarks/structures_bench.cpp`.
