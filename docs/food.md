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
| bread | 5 | 0.6 | 3 wheat (farming) |
| baked potato | 5 | 0.6 | potato in a furnace or on a campfire |
| harvest stew | 10 | 0.6 | bowl, baked potato, carrot, glowberry; leaves the bowl |
| gilded apple | 4 | 1.2 | apple and 8 gold ingots; always edible |

Recipes naming farming's items (wheat, carrot, potato, glowberry) load once
farming is on main; until then they are skipped with a warning. Carrot, potato
and glowberry get their own food values in the farming follow-up.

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

## Checking it

* Tests: tests/food_test.cpp. Benchmarks: BM_HungerStep, BM_CampfireStep (items_bench).
* Picture: `dc_combat_shot --scene food --frames 660 --every 30` (a hungry player
  builds a campfire, cooks venison and eats bread).

## Follow-ups

* Bone meal, melons, pumpkins and sugar cane (needs farming's growth code).
* Food values for carrot, potato and glowberry once farming lands.
* Difficulty (Q1): scale exhaustion by `hungerDrainScale`, starve floor per difficulty, gate healing on the natural-regeneration game rule.
* Status effects (L): pufferfish poison, gilded apple regeneration.
* Food drawn on the campfire for other players, smoke and crackle sounds (H).
