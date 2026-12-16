# Discoverable areas

Thirteen rare, colourful places to stumble upon, from the bright surface down
to hell. They are not marked on maps: the first time a player walks into one,
chat says "You found the Candy Meadow!".

Code: `game/content/structures/discoveries.*` (`game::DiscoveryPass`,
`game::DiscoveryWatcher`), blocks in `game/content/discovery_blocks.*`, art in
`tools/texgen/make_discovery_art.py`, tests `tests/discoveries_test.cpp`,
benchmark `benchmarks/discoveries_bench.cpp`.

## The areas

| Depth | Area | Where | What is there |
| --- | --- | --- | --- |
| Surface | Candy Meadow | meadows, flower fields, cherry groves | pink and mint grass, striped mushrooms, giant candy mushrooms, sugar crystal heaps |
| Surface | Painted Mesa | badlands, deserts, savanna | a banded butte (orange, cream, lavender, brown) with terraced sides and turquoise pools at its foot |
| Surface | Autumn Hollow | forests, birch, dark forest, taiga | red, gold and copper trees, leaf litter carpets, ferns, pumpkins |
| Surface | Glass Dunes | deserts, badlands | sunset-tinted dunes with leaning rose, amber and violet lightning-glass spikes |
| Surface | Rainbow Falls | hillsides (jungle, snowy plains, others) | 5-6 terraced mineral pools down the steepest slope, blue at the top cooling to yellow and rust |
| Shallow caves | Geode Pocket | stone stratum | a calcite shell lined with amethyst (rarer citrine, rose quartz) and glowing clusters |
| Shallow caves | Glowshroom Grotto | stone stratum | glow mycelium floor, blue and magenta glowshrooms, giant glowing caps |
| Shallow caves | Crystal Ice Cave | stone stratum under cold climates (mostly) | packed and bubble ice, pillars, icicle chandeliers |
| Deep caves | Verdigris Vault | deep stratum | green copper ruins, jade and copper veins, copper lanterns, a loot chest (`verdigris_chest`) |
| Deep caves | Ink Garden | deep stratum | black inkstone, curtains of cyan glowing vines, ink pools, spires |
| Deep caves | Bone Orchard | deep stratum | bone trees in ash, violet glow moss |
| Hell | Obsidian Glassworks | hell circles 1-8 | black glass floor with molten orange cracks, spires, lava pockets |
| Hell | Sulfur Flats | hell circles 1-8 | yellow sulfur crust, green glowing vents |

Surface areas take one chance per 384 m column (60%) and never come within
160 m of spawn, a town's ground or a ruin; about 15 surface areas per 4x4 km.
Cavern areas take one chance per cell of their stratum (`DiscoveryParams`).
Surface areas are registered as reserved ground (`game::worldReservedGround`),
so no trees grow through them.

## Hazards

- **Sulfur Flats**: standing within 3 m of a sulfur vent poisons (3 s, renewed
  every second). A potion of water breathing keeps the fumes out.
- **Obsidian Glassworks**: standing on molten glass burns (1 fire damage a
  second). Fire resistance stops it.

Creative and spectator players are never hurt; everyone gets the find message.

## Blocks

46 new blocks, registered last (`registerDiscoveryBlocks`). Every one drops
itself (autumn leaves, leaf litter and glow moss need shears; autumn leaves
drop sticks and saplings otherwise). See the table in
[crafting.md](crafting.md#how-each-block-is-obtained). Recipes: sugar from
sugar crystal, rose glass from sunset sand (furnace), dyes from candy
mushroom, amethyst, citrine and rose quartz.

## Screenshots

`dc_biome_shot --seed 1 --discovery KIND` frames the nearest area of a kind
(`--discovery list` counts every kind within 2 km).
