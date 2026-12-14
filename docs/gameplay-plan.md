# Gameplay plan: resistance, recipes, ores and progression

Status: written 2026-12-14. Sections marked **done** are implemented and
tested on this branch; the rest is the work plan, split into parallel
workstreams at the end. Design calls were made by Claude under the standing
rule (decide, then tell Ches).

Game shape reminder: Diablo 1 x Minecraft. The overworld is bright and safe,
and every stratum down (surface, stone, deep, hell) is darker, harder to mine
and better paid. Progression is the descent: each pickaxe tier opens the next
stratum's ores, and the last tier comes from hell itself.

## 1. What was already on main

* `dc::items` content file `game/assets/data/content.dcc` (format in
  [crafting.md](crafting.md)), every block obtainable (test
  `GameContent.EveryBlockIsObtainable`).
* Sticks from planks of all eight woods (2 planks -> 4 sticks) and bamboo,
  workbench from 4 planks, wooden tools from sticks only, stone, iron, gold,
  garnet and hellfire tools, shears, weapons and bows (PRs #16, #61, #62).
* `BlockInfo::hardness` = seconds to break by hand; tool speed divides it;
  blocks that need a better tier take 3x as long and drop nothing.
* Five ores: coal, iron, gold, garnet (the diamond) and hellfire (the
  netherite), plus brimstone pockets in hell.

So "craft sticks from wood and mining picks" already worked; this pass fixes
the feel (hardness, speeds), the leaf bug and ore rarity, and plans the rest.

## 2. Block hardness ("resistance") — done

Rule: **hardness = Minecraft hardness x 1.5**, which is exactly Minecraft's
bare-hand time for a block you can harvest by hand. Tool speeds are
Minecraft's multipliers, and the wrong-tier penalty is 3x (Minecraft's 5/1.5
is 3.3), so every break time lands within a few percent of Minecraft's.

| Block | Hand (s) | Right tool | Needs |
| --- | --- | --- | --- |
| plants, torches, flowers | 0 | - | - |
| leaves (all), snow | 0.3 | shears | - |
| glass | 0.45 | - | - |
| cactus, ladder | 0.6 | axe | - |
| dirt, sand, red sand, mud, podzol, ash, hay, thatch | 0.75 | shovel / hoe | - |
| grass, gravel, clay, dirt path, farmland, snowy grass | 0.9 | shovel | - |
| sandstone, cloth | 1.2 | pickaxe / shears | wood pick (sandstone) |
| plaster | 1.5 | pickaxe | - |
| terracotta | 1.9 | pickaxe | wood pick |
| stone, stone bricks, coral blocks, clay tiles | 2.25 | pickaxe | wood pick |
| logs, planks, timber frame (all woods), cobblestone, bone | 3.0 | axe / pickaxe | wood pick (stone kinds) |
| blackwood log and planks, workbench, barrel, crate | 3.75 | axe | - |
| deepstone, coal ore, iron ore, brimstone, slate tiles | 4.5 | pickaxe | wood / stone pick |
| gold ore | 5.0 | pickaxe | iron pick |
| furnace, lanterns | 5.25 | pickaxe | wood pick |
| garnet ore | 6.75 | pickaxe | iron pick |
| iron bars, bell | 7.5 | pickaxe | wood pick |
| hellrock | 3.0 | pickaxe | wood pick |
| hellfire ore | 45 | pickaxe | garnet pick |
| obsidian | 75 | pickaxe | garnet pick |

Ches's rule holds and is tested (`Progression.BareHandsBreakLeavesThenDirtThenLogs`):
leaves 0.3 s < dirt 0.75 s < grass 0.9 s < logs 3 s < stone by hand 6.75 s
(and no drop).

Examples with tools: stone with a wooden pickaxe 1.1 s, stone pickaxe 0.56 s,
iron 0.38 s; obsidian with a garnet pickaxe 9.4 s; hellfire ore with a garnet
pickaxe 5.6 s (Minecraft: diamond on obsidian 9.4 s, on ancient debris 5.6 s).

**Leaf fix.** Leaves were listed as "needs shears" (tier wood), so bare hands
got the 3x penalty: 0.9 s, slower than dirt, and no drop. Leaves now drop by
hand at full speed; shears are just faster. (Minecraft-style chance drops,
sticks and saplings from leaves, are workstream F.)

## 3. Tools and progression — done (speeds retuned)

| Tier | Made from | Opens | Speed | Uses |
| --- | --- | --- | --- | --- |
| hand | - | dirt, wood, leaves, sand | 1x | - |
| wood | 3-5 sticks | stone, coal, sandstone, hellrock | 2x | 60 |
| stone | cobblestone + sticks | iron ore | 4x | 132 |
| iron | iron ingots + sticks | gold ore, garnet ore | 6x | 250 |
| gold | gold ingots + sticks | like stone | 12x | 33 |
| garnet | garnet + iron ingot + sticks | obsidian, hellfire ore | 8x | 900 |
| hellfire | hellfire shards + obsidian + sticks | everything | 9x | 1600 |

`Progression.EachPickaxeTierNeedsThePreviousOne` walks the real content: with
bare hands only you reach logs, planks, sticks, a workbench and wooden tools
but no cobblestone; each pickaxe tier needs exactly the one before it; with
every tier, every tool in the game is craftable.

First minutes of play: punch a tree (3 s per log) -> 1 log = 4 planks -> 2
planks = 4 sticks, 4 planks = workbench -> 5 sticks = wooden pickaxe -> stone
gives cobblestone -> 8 cobblestone = furnace, 3 cobblestone + 2 sticks =
stone pickaxe -> coal ore + iron ore in the furnace -> iron pickaxe.

## 4. Ores by depth — done

Minecraft's heights mapped onto our strata: MC y 64 (sea level) = our sea
level 0; MC y 0 (deepslate) = `deepStart` -128; MC y -64 (bedrock) =
`hellStart` -512. So 1 MC block = 1 m above sea level, 2 m from sea level to
the deep, 6 m in the deep. Hell (below -512, circles every 96 m, forever) plays
the Nether's role.

Density = ore blocks per block of host rock at the ore's best height.
Measured by `Generator.OreRarityMatchesTheDesignTargets` over 32 chunks per
band (seed 11):

| Ore | Like | Where (m) | Profile | Peak target | Measured | Vein |
| --- | --- | --- | --- | --- | --- | --- |
| coal | coal | -128 .. +80 | triangle, peak +16 | 0.8% | 0.62% at -32..0 | 8-17 |
| iron | iron | -272 .. -16 | triangle, peak -96 | 0.5% | 0.49% | 4-10 |
| iron (small) | iron | -512 .. +40 | uniform | 0.09% | | 2-5 |
| iron (mountain) | iron upper | +24 .. +80 | triangle, peak +64 | 0.6% | | 4-10 |
| gold | gold | -512 .. -64 | triangle, peak -224 | 0.16% | 0.14% | 4-10 |
| gold (hell) | nether gold | hell | uniform | 0.15% | | 4-10 |
| garnet | diamond | -512 .. -96 | ramp, richest at -512 | 0.1% (half of exposed blocks skipped) | 0.09% | 2-6 |
| brimstone | nether quartz | hell | uniform | 0.4% | 0.41% | 8-18 |
| hellfire | ancient debris | hell | uniform, never touches air | 0.02% | 0.019% | 2-4 |
| copper | copper | -128 .. +48 | triangle, peak -32 | 0.5% | 0.41% at -32..0 | 5-12 |
| azurite | lapis | -320 .. -32 | triangle, peak -160 (a quarter of exposed blocks skipped) | 0.1% | 0.085% at -160..-128 | 3-7 |
| jade | emerald | mountain stone above +40 | uniform, single blocks | 0.06% | 0.060% (`Generator.LaterOresKeepToTheirBands`) | 1 |

Order check: coal > iron > gold > garnet > hellfire, as in Minecraft. Garnet
is richest just above the obsidian crust of hell, so the deep reward sits at
the threshold. Hellfire never shows in a cave wall: you dig for it, like
ancient debris. `GeneratorParams::oreDensity` still scales everything.
This changed every world's ores (golden hashes updated).

Copper, azurite and jade (workstream B) are game content registered after
every other block (`game/content/ore_blocks.cpp`), so no older block id moves;
the generator finds them by name and places them after the older ores from
their own random draws, so the older ores stay exactly where they were
(`Generator.LaterOresDoNotMoveOlderOres`). Copper and azurite need a stone
pickaxe, jade an iron one (`Progression.LaterOresNeedTheirPickaxes`).

Implementation: `engine/worldgen/src/ores.cpp`. Each ore draws veins at its
peak rate in every chunk and keeps each with probability profile(y), so the
random stream per chunk never depends on height and adding an ore never
reshuffles the others.

## 5. Recipe tree

Existing (content.dcc, unchanged): planks, sticks, workbench, torches, plant
fibre, hay, dirt path, farmland; all building and shaped blocks at the
workbench; furnace smelting (coal from coal ore, stone, iron/gold ingots,
hellfire shards, glass, clay tiles, cracked bricks); all tools; weapons and
bows; creature loot.

Planned additions, by tier (each belongs to a workstream below):

**Hand / wood age**
* Leaves drop sticks (20%) and saplings (5%) when broken by hand; apples from
  oak leaves (1%) (F).
* Saplings grow trees (F). Plant fibre string -> bow string (exists as fibre).
* Chest: 8 planks at the workbench (E). Bed: 3 cloth_white + 3 planks, sets
  respawn (E).
* Campfire: 3 sticks + 1 coal or charcoal + 3 logs, cooks food, light 15 (D).

**Stone age**
* Furnace fuel slot: coal 8 smelts, charcoal 8, log/planks 1.5, stick 0.5;
  the smelting recipes drop their coal ingredient (A).
* Charcoal: 1 log in the furnace -> 1 charcoal; torches from charcoal (A).
* Stone tools exist; stone sword exists.
* Copper (new ore, shallow): copper ingot -> copper lantern, bucket (3
  copper, Minecraft uses iron, we use the earlier metal so water/lava handling
  comes before iron), spyglass later (B, E).

**Iron age**
* Armour: helmet 5, chest 8, legs 7, boots 4 of material; leather from deer
  hides, iron, garnet, hellfire (+ obsidian) (C).
* Shears exist. Iron bars, lanterns, bells exist.
* Azurite (new ore, deep, lapis-like): blue dye, later enchanting (B).
* Anvil (31 iron) to repair tools with their material (C, later).

**Deep / garnet age**
* Garnet tools and sword exist. Garnet armour (C).
* Jade (new ore, mountains only, emerald-like, single blocks): town trade
  currency for townsfolk (B, then towns/creatures).

**Hell / hellfire age**
* Hellfire tools exist; hellfire armour (C); soul lanterns exist.
* Brimstone -> gunpowder-like "sulphur" for bombs (later, Diablo flavour).

## 6. Parallel workstreams

Each is independent of the others unless noted; all follow CLAUDE.md
(header changes in their own small PR first, a test per behaviour, a
benchmark per hot path) and update `content.dcc`, `docs/crafting.md` and the
`EveryBlockIsObtainable` rule.

| | Workstream | Scope | Touches | Depends on |
| --- | --- | --- | --- | --- |
| A | Furnace fuel and charcoal | fuel values by tag, furnace with input/fuel/output slots and smelt time (server-side ticking), charcoal, drop coal from smelting inputs, furnace UI | items, sim, game/client UI, content | - |
| B | New ores: copper, azurite, jade | blocks + 32x32 textures (art rules), `WorldgenBlocks` header PR, ore specs and rarity test rows, ingots/gems, first recipes (copper lantern, blue dye, jade as trade item) | worldgen, game/content, textures, content | - |
| C | Armour | 4 armour slots in the inventory, damage reduction in combat, leather/iron/garnet/hellfire sets, held/worn drawing on the avatar | items, sim combat, client, content | - (leather needs creature loot rows) |
| D | Food and cooking | food items from animals and crops, eating heals hearts, campfire cooking, wheat/carrot crops on farmland | items, sim, creatures loot, game/content | A for furnace cooking (campfire works alone) |
| E | Storage and utility blocks | chests (block inventories, saved), beds (respawn), buckets picking up and placing water/lava sources | world, sim, items, client UI | B for copper buckets (iron fallback) |
| F | Tree and leaf drops | chance drops on blocks (`[drop]` with chance, like loot), sticks/saplings/apples from leaves, saplings that grow trees | items (header PR), sim, game/content nature | - |

Suggested starts now: A, B, C and F (no dependencies); D and E after A and
B have their headers in.
