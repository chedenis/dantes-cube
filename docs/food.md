# Food, hunger and cooking

Workstream D of the parity plan: a food bar beside the hearts, eating,
healing when fed, starving, raw meat from animals and cooking it on a
campfire or in a furnace. Minecraft's rules and numbers, our own foods.

![Building a campfire, cooking venison and eating bread](images/food.png)

## The food bar

* 20 food points, drawn as ten bread rolls at the right end of the hotbar
  (game/client/combat_hud.cpp). They empty from the left and shiver at 6 or less.
* Rules live in `dc/items/hunger.hpp` (pure, unit tested); the sim keeps a
  `HungerState` per player and sends the bar in `EntityState::food` (protocol v9).
* Exhaustion: sprinting 0.1 per metre, swimming 0.01 per metre, a jump 0.05
  (0.2 sprinting), a broken block 0.005, a swing 0.1, getting hurt 0.1. Every 4
  exhaustion takes a point of saturation, or of food once saturation is gone.
* Healing: a full bar with saturation left heals a point every 0.5 s; 18 or more
  heals a point every 4 s. Each point healed costs 6 exhaustion.
* Starving: at 0 food a point of damage every 4 s, never below
  `HungerRules::starveFloor` (1 on normal; difficulty levels will set 10 / 1 / 0).
* Sprinting needs more than 6 food; the client predicts the same so there is no rubber-banding.
* Respawning gives a full bar (5 saturation). The bar is saved in players.dcp
  (`food <points> <saturation> <exhaustion>`); older saves start full.
* `SimConfig::hunger = false` keeps the bar full and turns food healing off.

## Eating

Hold use (right click / RT) with food in hand. After `eat_seconds` (1.6 s) the
server eats one, and keeps going while use is held. A bar under the crosshair
shows the progress. Food is refused on a full bar unless it is `always_edible`.
Stews leave their bowl in your hand. When the crosshair is on a block the held
item is for (a seed to plant, a campfire to cook on, a furnace, a sign) use does
that instead of eating.

## Foods (content.dcc)

`food = <points> <saturation modifier>` on an `[item]`, plus optional
`eat_seconds`, `always_edible = true` and `leftover = bowl` (define the bowl first).

| Food | Points | Saturation | From |
| --- | --- | --- | --- |
| raw venison / cooked venison | 3 / 8 | 0.3 / 0.8 | fawn loot (1-3) |
| raw rabbit / roast rabbit | 3 / 5 | 0.3 / 0.6 | rabbit loot |
| raw chicken / roast chicken | 2 / 6 | 0.3 / 0.6 | chicken loot |
| raw duck / roast duck | 2 / 6 | 0.3 / 0.6 | duck loot |
| raw fish / cooked fish | 2 / 5 | 0.1 / 0.6 | minnow, reef fish |
| raw crab / cooked crab | 2 / 5 | 0.1 / 0.6 | crab |
| apple | 4 | 0.3 | oak leaves |
| carrot / potato / glowberry | 3 / 1 / 2 | 0.6 / 0.3 / 0.1 | farming (eaten when not aimed at farmland) |
| bread | 5 | 0.6 | 3 wheat (farming) |
| baked potato | 5 | 0.6 | potato in a furnace or on a campfire |
| harvest stew | 10 | 0.6 | bowl, baked potato, carrot, glowberry; leaves the bowl |
| gilded apple | 4 | 1.2 | apple and 8 gold ingots; always edible |
| melon slice | 2 | 0.3 | melons (wild in jungles, or grown from melon seeds) |
| pumpkin pie | 8 | 0.3 | pumpkin and sugar at a workbench |

A second `[loot <creature>]` section adds to the first, so the meat drops sit
with the food items at the end of the file.

## Campfires

* Crafted from 3 sticks, a coal or charcoal and 3 logs (oak, pine or birch). A
  cross-shaped block you can walk into (it burns a point a second), light 14,
  mined fastest with an axe.
* Use it with raw food in hand to put one on a free spot (4 spots). Each cooks
  in 30 s (`SimConfig::campfireCookSeconds`) with no fuel and pops off as a
  dropped item. A campfire cooks what a furnace would (the food's smelting
  recipe) but only food.
* Rules in `dc/items/campfire.hpp`; the sim keeps campfires by voxel, ticks them
  while unloaded and saves them to campfires.dcf. Breaking one gives the raw food back.

## Bone meal, melons, pumpkins and sugar cane

![Melon and pumpkin stems at every stage with their fruit, sugar cane by the water](images/food_plants.png)

* **Bone meal**: 1 bone (hell, bone knights) makes 3 by hand. Use it on a
  growing block (anything `GrowthRules::grows`): a crop or melon/pumpkin stem
  jumps 2 to 5 stages, never past ripe; a block that grows into something
  bigger (a sapling's tree, a ripe stem's fruit, the next piece of sugar cane)
  does so with a 45% chance. On grass with air above it sprouts tall grass
  (and one time in eight a flower) on grass within 3 blocks. One is used
  whenever the target could grow, even when the 45% roll fails; ripe crops,
  stone and the like keep it. Server: `Sim::Impl::applyBoneMeal` (items tagged
  `fertilizer`); the client sends a Place edit with `kAir` and a no-op
  prediction, like the hoe and the campfire.
* **Melons and pumpkins**: `melon_seeds` (1 per melon slice, by hand) and
  `pumpkin_seeds` (4 per pumpkin) plant `<fruit>_stem` on farmland. Stems have
  4 stages and ripen like crops (water within 4 blocks, about 3x faster). A
  ripe stem puts its fruit on a free side whose block below is dirt, grass,
  farmland, podzol or mud, one fruit at a time, and stays to grow the next.
  A melon breaks into 3-7 `melon_slice`s (food 2, 0.3; 9 make a melon back at a
  workbench); a pumpkin drops itself. Both mine faster with an axe.
* **Sugar cane**: a reed on grass, dirt, sand, red sand, podzol or mud with
  water beside that block (or on more cane). The top grows a block every 60-120
  s up to 3 tall. Breaking a piece, or the water drying up or being filled in,
  pops it and everything above it. 1 cane makes 1 `sugar` by hand.
* **Pumpkin pie** = pumpkin + sugar at a workbench (food 8, 0.3).
* **Cake** = 3 wheat + 2 sugar + 2 eggs at a workbench (food 14, 0.2, eaten whole in 2.4 s). No milk: a recipe would use up the copper bucket.
* **In the world** (`NatureFeatures::foodPlant`): on columns the biome tables
  left bare, sugar cane (1-3 tall) by water at the soil's level, and in one
  16x16 cell in 12 a patch (radius 3) of melons (jungle) or pumpkins (meadow,
  forests, taiga) on grass or podzol, never on town ground.
* Code: blocks and rules in `game/content/plant_blocks.*` (registered after the
  campfire; `makePlantGrowth`, part of `makeGameGrowth`). The Sim now also
  scans freshly generated chunks for growing blocks (wild sugar cane grows),
  keeps the timer of a block that grew something beside it and stayed, and
  checks plants above and beside every edited voxel (fluid edits included).
* Art: `tools/texgen/make_plant_art.py` (run after `gen_block_textures.py` and
  `make_food_art.py`; adds `plant_*` ramps to palette.json). Melon and pumpkin
  stems share the `fruit_stem` layers.

## Checking it

* Tests: tests/food_test.cpp, tests/food_plants_test.cpp. Benchmarks: BM_HungerStep, BM_CampfireStep,
  BM_GrowRipeStemDry (items_bench).
* Picture: `dc_combat_shot --scene food --frames 660 --every 30` (a hungry player
  builds a campfire, cooks venison and eats bread). The plants:
  `dc_biome_shot --biome meadow --at 400,0 --farm --eye 202.5,19.5,-73 --look 194,15.5,-68`.

## Follow-ups

* Bone meal particles on the client; Minecraft's attached (bent) stem pointing at its fruit.
* Cocoa, beetroot, sweet berries, cake (sugar is ready for it).
* Difficulty (Q1): scale exhaustion by `hungerDrainScale`, starve floor per difficulty, gate healing on the natural-regeneration game rule.
* Status effects (L): pufferfish poison, gilded apple regeneration.
* Food drawn on the campfire for other players, smoke and crackle sounds (H).
