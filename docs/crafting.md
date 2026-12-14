# Items, inventory and crafting

Everything here runs on the server. Clients send requests on their
`PlayerCommand`s and see the result in a replicated inventory snapshot.

## Playing

* Breaking a block puts its drop straight into your inventory (stone drops
  cobblestone; everything else drops itself). If the inventory is full, the
  drop pops out of the block as an item lying in the world (`EntityKind::Item`,
  replicated with its item and count). Walk within 1.5 m to pick it up once you
  have room. Items fall, slide to a stop and despawn after 5 minutes.
* In crafting mode, middle click / pad West throws one of the selected hotbar
  item; in the ImGui *Crafting* panel, right click a slot to throw the stack.
  Thrown items can't be picked up for 1.5 s, so they don't bounce straight back.
* Inventories, hotbar slot and position are saved with the world in
  `<world>/players.dcp` (text, items by name) and come back when a player with
  the same name joins again. A second player with the same name starts empty,
  so items are never duplicated. Items lying in the world are not saved.
* The hotbar is slots 1-9. Mouse wheel / shoulder buttons pick the slot, middle
  click / pad West picks the slot holding the block you look at. Right click
  places one of the selected item; you can only place what you carry.
* **E** (pad **Y/North**) opens crafting: wheel or shoulders cycle recipes (the
  log says which one is selected and whether you can make it), right click
  crafts one, E or left click closes. The ImGui overlay also has a *Hotbar* and
  a *Crafting* panel (click a recipe; click two slots to move or swap them);
  they appear on screen once the renderer draws the ImGui overlay.
* Some recipes need a station within 4 m: a **workbench** (from 4 planks) or a
  **furnace** (8 cobblestone at a workbench). Furnace recipes take coal as fuel.
* `--creative` (client or server) turns inventories off and lets players place
  any block, as before. `--autopilot` demo recordings imply it.

## Content file

`game/assets/data/content.dcc` defines items, drops, natural blocks and recipes.
It is copied to `bin/assets/data/` at build time; client and server must load
the same file (the server sends a hash in `ServerWelcome`; a client with
different content is refused).

```
# comment
[item iron_ingot]          # non-block item; every block already has an item
kind = material            # material | tool | weapon | armor | consumable
max_stack = 64             # 1 for unique gear
tags = metal               # free-form tags
display = Iron ingot       # optional; default comes from the name

[drop stone]               # what breaking a block gives (default: itself)
item = cobblestone         # "2 coal", or "none"

[natural]                  # blocks the world generates (checked by tests)
blocks = stone dirt grass

[unobtainable]             # deliberately unobtainable blocks
blocks = lava

[recipe iron_ingot]        # unique name
in = iron_ore, coal        # shapeless inputs, "N name" for counts
out = iron_ingot           # "N name"
station = furnace          # optional block that must be within reach
```

Names are block and item names, never numeric ids. An entry that names a block
this build does not register yet is skipped with a warning, so recipes for
upcoming blocks live in the file before the blocks land.

Shaped-block variants (an east-facing stair, a top slab) are held, dropped and
crafted as their plain block: `game::blockFamily()` maps a variant to it.

**Every block must be obtainable.** `GameContent.EveryBlockIsObtainable` fails
if a registered block is neither natural (and dropped) nor craftable from
obtainable inputs. Add a recipe or a natural source with every new block.

## How each block is obtained

Natural sources: worldgen places the terrain, ores and hell blocks; the game's
nature pass (`game/content/nature_features.cpp`) adds trees, plants and
gravel/clay pockets on the surface.

Trees are placed from `Generator::surfaceHeight()`, so any pass that reshapes
the ground afterwards (towns flattening their plaza) must reserve that ground:
pass a `ReservedGround` callback to `makeNatureFeatures` returning the discs it
reshapes, and no tree grows within 3 m of them. With towns the client and server
mains use `game::townReservedGround(towns)` from `game/content/town_ground.hpp`:

```cpp
auto towns = std::make_shared<game::TownPass>(registry);
passes.push_back(game::makeNatureFeatures(registry, game::townReservedGround(towns)));
passes.push_back(towns); // after nature: towns clear the air above their discs
```

| Block | Source |
| --- | --- |
| stone, dirt, grass, sand | terrain (stone drops cobblestone; smelt 4 cobblestone + coal for 4 stone) |
| deepstone, obsidian, hellrock, ash, brimstone, bone | deep and hell strata |
| coal_ore, iron_ore, gold_ore, garnet_ore, hellfire_ore | ore veins |
| lava | unobtainable (not a holdable block) |
| oak_log, oak_leaves | oak trees on lowland grass |
| pine_log, pine_needles | pine trees on hills |
| blackwood_log | blackwood trees on the highest ridges |
| gravel | pockets in the soil |
| clay | pockets in beach sand |
| tall_grass, flower_red, flower_gold | on grass |
| oak/pine/blackwood planks | 1 log -> 4 planks (hand) |
| cobblestone | breaking stone |
| mossy_cobblestone | cobblestone + oak leaves (workbench) |
| workbench | 4 oak or pine planks (hand) |
| furnace | 8 cobblestone (workbench) |
| ladder | 7 sticks -> 3 (workbench) |
| *_stairs, *_slab (oak, pine, blackwood, cobblestone, stone, stone_bricks) | 6 -> 4 stairs, 3 -> 6 slabs (workbench) |
| oak/pine/blackwood fence | 4 planks + 2 sticks -> 3 (workbench) |
| stone_bricks | 4 stone -> 4 (workbench) |
| mossy_stone_bricks | stone bricks + oak leaves (workbench) |
| cracked_stone_bricks | 2 stone bricks + coal -> 2 (furnace) |
| sandstone | 4 sand (workbench) |
| flagstones | 2 stone + 2 sandstone -> 4 (workbench) |
| cobbled_road | 2 cobblestone + 2 gravel -> 4 (workbench) |
| dirt_path | 4 dirt + gravel -> 4 (hand) |
| farmland | dirt + stick (hand) |
| plaster | 2 sand + clay -> 2 (workbench) |
| timber_frame | plaster + 2 sticks (workbench) |
| timber_frame_cross | timber frame + stick (workbench) |
| hay_bale | 9 tall grass (workbench) |
| thatch | hay bale -> 4 (workbench) |
| clay_tiles | 2 clay + coal -> 2 (furnace) |
| wood_shingles | 3 oak or pine planks -> 4 (workbench) |
| slate_tiles | 4 deepstone -> 4 (workbench) |
| stained_planks | 4 oak planks + coal -> 4 (workbench) |
| glass | 2 sand + coal -> 2 (furnace) |
| glass_pane | 6 glass -> 16 (workbench) |
| iron_bars | 6 iron ingots -> 16 (workbench) |
| torch | coal + stick -> 4 (hand) |
| lantern | iron ingot + torch (workbench) |
| soul_lantern | iron ingot + brimstone (workbench) |
| barrel | 7 oak planks (workbench) |
| crate | 4 oak planks + 4 sticks (workbench) |
| cloth_white | 4 plant fiber (from tall grass) (workbench) |
| cloth_red / cloth_blue | white cloth + red flower / pine needles (workbench) |
| banner | 6 red cloth + stick (workbench) |
| door, trapdoor | 6 oak planks -> 3 doors / 2 trapdoors (workbench) |
| bell | 4 gold ingots (workbench) |

Items that are not blocks: stick (2 planks -> 4), coal (smelt coal ore -> 2),
iron and gold ingots (ore + coal), garnet (garnet ore, workbench), hellfire
shard (hellfire ore + coal), plant fiber (tall grass -> 2).

Blocks from the town and shaped-block work are listed by their planned names;
their recipes activate as soon as those blocks are registered.

## Code map

* `engine/items`: `ItemRegistry`, `Inventory` (9 hotbar + 27 slots),
  `loadContent()`, `unobtainableBlocks()`, saved-player text format
  (`player_save.hpp`). Pure logic, no platform code.
* `engine/sim/src/sim.cpp`: pickup on break, placement from the selected slot,
  crafts and slot moves (`InventoryRequest`), station check, inventory
  snapshots in `TickResult::inventories`.
* `engine/net`: protocol v2 (`InventoryRequest`, `InventorySnapshot`,
  `ServerWelcome::contentHash`); inventories go to their owner only, on the
  reliable channel.
* `engine/client`: places from the hotbar when the server runs inventories;
  `Client::requestCraft()`, `requestMoveSlot()`, `requestDrop()`, `inventory()`.
* `game/content`: crafting stations, content loading, nature feature pass.
* `game/client/inventory_ui.cpp`: hotbar HUD, held block and the inventory/crafting screen (renderer UI quads).
* `engine/client/src/item_quads.cpp`: item pickups drawn as world quads.
* `engine/client/src/block_effects.cpp`: break effects (below).

## Break effects

All client side and purely visual, drawn as renderer world quads, so split
screen and every texture set work without new art:

* **Cracks** while a block is mined: soft hairline cracks that creep out from
  near the middle of each face over ten stages and deepen as they spread. They
  darken the block's own colours (`render::UiTexture::Multiply`, a warm brown
  multiply with anti-aliased edges) instead of painting black on top, so they
  suit any texture set and any lighting, caves included. The pattern is fixed
  per voxel and face, so it grows steadily instead of flickering.
* **Chips** when a block breaks: 36 small pieces (12 for plants), each cut from
  a random face texture of the broken block, so they match whatever texture
  set is loaded (repo 32px, painted, or a local pack). They hop out, fall,
  land on solid voxels and shrink away within 1.5 s.
* **Dust** while digging: two small specks off the face being dug every 0.09 s.
* Breaks by other machines, creatures or the world (anything that turns a
  block into air or plain fluid) get chips too; our own breaks show them as
  soon as they are predicted.
* At most 640 particles per client; the oldest are replaced.
* Sound hook: `BlockEffects::setBreakListener` gets a `BreakEvent` (voxel,
  block, local) for every break. Nothing listens yet; the audio module can
  attach there.

No crack or particle art ships with the GhibliBlocks pack (checked
2026-12-13: no `destroy_stage_*` or `textures/particle`), so there is no
loader for it.

## Ready for Diablo-style items

`ItemKind` already has tool, weapon, armor and consumable; `ItemStack::instance`
(nonzero = a unique item that never stacks) is carried on the wire, so rolled
affixes and durability can live in a server-side instance table without another
protocol change to inventories.

## Follow-ups

* Drawing dropped items (the client has them as entities; nothing draws entities yet).
* Saving items lying in the world.
* An on-screen hotbar needs the renderer to draw the ImGui overlay (or a HUD pass).
* Break time from hardness and tools; furnace fuel as its own slot.
