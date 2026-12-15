# Farming

Hoes, seeds and crops (thread "Add farming with seeds and crops"). Cooking and
eating belong to workstream D of [gameplay-plan.md](gameplay-plan.md); the
produce here is ready for it (`food` and `crop` tags, consumable kinds).

![A farm with every crop at every stage](images/farming.png)

## How it plays

1. **Till.** Use a hoe on the top of dirt, grass, dirt path, snowy grass or
   podzol (with air above) to make farmland (`[till]` in `content.dcc`).
2. **Find seeds.** Breaking tall grass still drops the grass (for fibre) and
   sometimes a seed: wheat seeds 12.5%, a carrot 1.5%, a potato 1.5%. Ferns
   give wheat seeds 8% and the rare glowberry 2%.
3. **Plant.** Place the seed item on farmland. Seeds go on farmland only.
4. **Wait.** Each crop has 4 stages (`<crop>_crop`, `_1`, `_2`, `_3` = ripe).
   A stage takes 50 to 100 s when water is within 4 blocks of the farmland
   (horizontally, at its level or one above), so about 2.5 to 5 minutes from
   seed to harvest. On dry farmland each attempt only advances one time in
   three, so roughly three times slower. Crops never grow off farmland.
5. **Harvest.** Break the crop (instant, any tool or hand). Unripe crops give
   their seed back.

| Crop | Planted with | Ripe harvest | Notes |
| --- | --- | --- | --- |
| wheat | `wheat_seeds` | 1 `wheat` + 1-3 seeds | 9 wheat = hay bale (workbench); bread is workstream D |
| carrot | `carrot` | 2 carrots + 1-2 (50%) | consumable, `food` |
| potato | `potato` | 2 potatoes + 1-2 (50%) | consumable, `food`; baked potato is workstream D |
| glowberry | `glowberry` | 2 glowberries + 1 (40%) | fantasy crop: ripe bushes give light 9 |

Melon and pumpkin stems, sugar cane and bone meal are in
[food.md](food.md#bone-meal-melons-pumpkins-and-sugar-cane): stems are planted
on farmland like seeds and put their fruit beside them once ripe; bone meal
makes any of these grow faster.

Breaking the farmland under a crop (or anything else that leaves it without
farmland below) pops the crop off as its drops.

## Code map

* Blocks and rules: `game/content/crop_blocks.*` (`registerCropBlocks`, last
  of the game blocks; `makeCropGrowth`; `makeGameGrowth` = saplings + crops,
  what the server, client and `dc_agent` mains set as `SimConfig::growth`; it
  also holds `makePlantGrowth`, game/content/plant_blocks.*).
* `dc::sim::GrowthRules::canStay` (header PR #79): the Sim refuses a placement
  where it is false and breaks a plant whose block below changes.
* Sim (`engine/sim/src/sim.cpp`): a grown stage that grows on gets a new timer.
  Timers are not saved; crops in a saved chunk restart theirs when it loads.
* Content (`game/assets/data/content.dcc`, end of file): seed items with
  `block = <crop>_crop`, drops per stage, chance drops on tall grass and ferns.
  Crop stage blocks are `[unobtainable]`: players hold the seed, never a stage.
* Icons: items that plant a block of another name keep their own icon layer
  (`hasIconLayer` in `game/client/inventory_ui.cpp` and
  `engine/client/src/item_quads.cpp`); plants show flat in the inventory.
* Art: `gen_<crop>_crop` and `gen_<item>_icon` in
  `tools/texgen/gen_block_textures.py` (32x32, full colour, not tinted).
* Picture: `dc_biome_shot --biome meadow --at 400,0 --farm`.

## Later

Farmland that looks wet near water, trampling, crops in town
gardens (towns thread), placing seeds by right-click prediction on the client
(today the client predicts and the server refuses off farmland).
