# World generation (WS5)

`dc::worldgen::Generator::generate(ChunkCoord)` is a pure function of the
seed, the `GeneratorParams` and the chunk coordinate. It never reads
neighbouring chunks, so any worker thread can generate any chunk in any order.

## Pipeline per chunk

1. **Sky fast path.** Chunks wholly above `seaLevel + surfaceAmplitude` are
   air (plus feature passes).
2. **2D fields** at full resolution (32x32): surface height (5-octave FBm,
   soft-clamped to `seaLevel +/- surfaceAmplitude`) and a jitter field that
   wobbles soil depth, strata boundaries, circle floors and lava lines.
3. **3D fields** sampled every 4 m (9^3 per field) and interpolated:
   cheese caverns (stone and deep strata, stretched horizontally), two
   simplex fields whose joint zero crossing makes worm tunnels, and hell
   caverns. Caverns fade in over the top 12 m so hills are not hollow.
4. **Strata.** grass/sand, dirt, stone down to `deepStart`, deepstone down to
   `hellStart` with a 3 m obsidian crust, then circles of hell every
   `hellCircleThickness` metres, forever: ash, hellrock, brimstone, bone,
   hellrock, repeating, each with a 2-3 m obsidian floor. Open space in the
   lowest fifth of each circle fills with lava.
5. **Ores.** Per chunk, a seeded number of random-walk veins per ore, kept
   inside the chunk, replacing host rock only. Coal (shallow), iron, gold
   and garnet (deep), brimstone pockets and hellfire ore (hell).
   `oreDensity` scales every rate.
6. **Feature passes** (`Generator::addFeaturePass`): the hook for quest
   sites, shrines and dungeon rooms. A pass places structures from
   `hashAt()` over coarse cells and writes only the part inside the chunk.
   See `FeaturePassesStampWholeStructuresAcrossChunks` in
   `tests/worldgen_test.cpp` for a worked example.

Surface biomes (climate, terrain shaping, biome soils) are described in
[biomes.md](biomes.md).

## Determinism

* FastNoise2 is fetched at v1.1.1 with `FASTNOISE2_STRICT_FP=ON`. Its output
  was checked bit-identical across SSE2, SSE4.1, AVX2 and AVX-512, and
  `GenSingle2D` matches the grid output (so `surfaceHeight()` matches chunks).
* Our own float code builds with `-ffp-contract=off` (no compiler-chosen FMA).
* `Generator.MatchesGoldenHash` pins the output for a fixed seed. GCC Debug
  and Clang Release agree; CI checks MSVC. If a change to generation is
  intended, update the constant in the same PR: it changes every world.

## Blocks

`registerWorldgenBlocks()` adds deepstone, the ores, obsidian, ash,
brimstone, bone, lava (not solid, light 15) and hellfire ore after the core
blocks. Missing names fall back to host rock, so a core-only registry
(tests, tools) still generates valid ids.

## Tools and budgets

* `worldgen_slice` writes a PNG cross-section (default 512 x 1,000 m,
  `--xray 1` overlays ores in the 32 m slab behind each pixel).
* `benchmarks/worldgen_bench.cpp`: one benchmark per stratum plus a
  4-thread run. Budget is 150 us per chunk on one thread; on a 2.1 GHz
  cloud container (Clang Release) the range is 70-100 us (surface ~90 us, hell boundary ~100 us).
