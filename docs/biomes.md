# Surface biomes

Sixteen biomes chosen by a climate field, each with its own ground, trees,
plants, grass/leaf colour, water look, animals and town style. Code:
`dc/worldgen/biome.hpp` (public), `engine/worldgen/src/biome.cpp`,
`game/content/biome_blocks.*`, `game/content/nature_features.cpp`,
`engine/client/src/climate_tint.cpp`, `engine/render/shaders/climate.glsl`.

## Climate

`sampleClimate(field, x, z)` gives temperature, humidity, variety and a
mountain strength, each a 3-octave value-noise fBm (own integer hash, so the
GLSL twin in `climate.glsl` matches) over a 90 m domain warp. Cell sizes:
temperature 1100 m, humidity 800 m, variety 340 m, mountains 1400 m
(`GeneratorParams::biomeScale` scales them all). Within
`spawnMeadowRadius` (320 m) of the origin the climate fades to a mild meadow
so the home town always stands on green grass.

Worldgen samples the climate on an 8 m lattice (`kClimateStep`) and
interpolates per column; `Generator::climateAt()` uses the same lattice, so
`surfaceHeight()`, `biomeAt()` and `generate()` agree exactly.

## Terrain shaping

* Mountains: `+ mountains^2 * mountainHeight` (56 m), snow above about
  sea + 44 m (lower when colder).
* Swamps: humid temperate land is pressed toward sea level (flat, wet).
* Badlands: up to +14 m, terraced into 7 m mesa steps with terracotta bands.

`Generator::maxSurfaceHeight()` bounds every column; generation skips the
climate work in chunks far below the surface and treats chunks above their
own mountain bound as sky.

## Biomes

| Biome | Climate | Ground | Trees / plants | Animals |
|---|---|---|---|---|
| Ocean, Beach | below / at sea level | sand, gravel, clay | — | crab |
| Meadow | mild (spawn) | grass | sparse oak, tall grass, flowers | rabbit, fawn, hedgehog, chicken |
| Flower field | mild, low variety | grass | flowers, allium, cornflower | hedgehog, chicken |
| Forest | mild, humid | grass | oak, some birch | fawn, hedgehog |
| Birch forest | cool, humid | grass | birch | fawn, hedgehog |
| Dark forest | humid, high variety | grass, podzol | dark oak (big crowns), fern | fawn |
| Cherry grove | humid or high variety | grass | cherry, pink petals | fawn, hedgehog |
| Taiga | cold | grass, podzol | pine, fern | rabbit, fawn |
| Snowy plains | very cold | snowy grass | sparse pine | rabbit |
| Snowy peaks | high mountains | snow, stone | — | rabbit |
| Desert | hot, dry | sand over sandstone | cactus, dead bush | — |
| Badlands | hot, very dry, mesas | red sand, terracotta bands | dead bush, dry grass | — |
| Savanna | hot, semi-dry | grass | acacia (leaning, flat crown), dry grass | chicken |
| Jungle | hot, humid | grass | jungle trees, bamboo, fern | chicken |
| Swamp | humid temperate lowland | grass, mud, clay | oak, fern | frog |

Town style follows the biome at the plaza (not for the home town): desert,
badlands and savanna build **Desert** towns (sandstone, acacia, clay tiles),
snowy plains, taiga and peaks build **Alpine** towns (pine logs, shingles).

## Colours and water

Grass, leaves, needles and vines are greyscale and tinted at runtime. The
client hands the renderer a `ClimateTint` (the same climate field plus a 5x5
table of multipliers over humidity x temperature, 1 = the meadow, the pack's
default look); `chunk.frag` evaluates the climate per pixel, so colours blend
smoothly across borders.

Water (Ches, 2026-12-13): the painted **Storybook** cobalt (fluids option D)
everywhere, the painted **Lagoon** turquoise (option C, layer `water_lagoon`)
in hot climates. Both are full colour, so instead of a tint the fluid shader
blends the lagoon layer over the water layer by the table's lagoon weight.

## New blocks

snow, snowy_grass, podzol, mud, red_sand, red_sandstone, terracotta (plain,
orange, white, brown), birch/jungle/acacia/dark_oak/cherry log, planks and
leaves, cactus, dead_bush, dry_grass, fern, pink_petals, allium, cornflower,
bamboo. Names follow the usual block-game names so a local texture pack
folder (`DC_BLOCK_TEXTURE_SRC`) maps onto them; every one also has an
original 32x32 texture in the repo (`tools/texgen`). Every block is
obtainable (`content.dcc`: natural drops, plank/stick/workbench recipes per
wood, red sandstone from red sand).

Cross-shaped plants (ferns, petals, flowers) are only placed once `tall_grass`
is registered with the Cross shape (shapes implementation); until then only
cactus is placed.

## Decisions (made for Ches)

* Climate-noise biomes (temperature x humidity + variety), not a Voronoi map.
* Spawn is always a meadow; biomes start a few hundred metres out.
* `GeneratorParams::biomes = false` reproduces the pre-biome world exactly
  (golden hash test `BiomesOffMatchesPreBiomeGoldenHash`).
* Leaves stay opaque cubes for now (cutout leaves are a renderer follow-up).

## Tools

* `biome_map --seed 1 --size 384 --scale 16 --out map.png`: top-down map with
  hill shading and biome coverage.
* `dc_biome_shot --biome jungle --out shot.png`: renders the nearest region of
  a biome with trees, plants, towns and the climate tint.
