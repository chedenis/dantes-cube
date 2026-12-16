# Items, inventory and crafting

Everything here runs on the server. Clients send requests on their
`PlayerCommand`s and see the result in a replicated inventory snapshot.

## Playing

* Breaking a block pops its drop out of the block as a small item lying on the
  ground (stone drops cobblestone; everything else drops itself), as long as
  you hold a good enough tool for it (see Tools below). Blocks show as a little
  spinning, bobbing cube; flowers, grass and ladders as a flat picture of
  themselves. It is an `EntityKind::Item` (replicated with its item and count)
  and can't be picked up for 0.6 s, so you always see it land. Walk within
  1.5 m to pick it up (once you have room). Items fall, slide to a stop and
  despawn after 5 minutes. Creative (no content) breaks drop nothing.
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
* **E** (pad **Y/North**) opens the inventory with the **recipe book** beside
  it (`game/client/recipe_book.hpp`, drawn by `inventory_ui.cpp`). The book
  only lists what can be made where you are: E shows recipes made by hand;
  using a **workbench** (right click / LT, crouch to place against it
  instead; `Client::takeStationUse`) opens the same screen titled
  "Workbench" with its recipes too. Furnace and smithing recipes stay in
  those blocks' own screens.
  * A grid of what can be made. Ready recipes come first (green, with the
    output count), then ones you have the inputs for but need a station in
    reach (amber, with the station's icon in the corner), then the rest, dimmer
    the less of the inputs you have. Recipes for the same item are one tile (planks from any
    log); it uses the variant you can make.
  * Tabs: all, building, equipment (tools, weapons, armour), food, materials. A search box (click it and type; any tab; Enter or Esc stops
    typing, right click clears) and a **Craftable** filter.
  * Under the grid: the chosen recipe's name, each input with have/need (green
    or red), and what to do: "Click: make 4, Shift+click: make all (48)",
    "Stand near a workbench to make this", or what is missing.
  * Mouse: click a tile makes one, shift-click as many as the inputs allow,
    wheel scrolls. Controller: RB into the book, stick / d-pad move on the
    grid, A makes one, Y all, X the craftable filter, LT / RT switch tabs, LB
    back to the inventory. Whether a station is in reach comes from
    `Client::stationNear` (the server's own 4 m test on the client's world).
* Some recipes need a station within 4 m: a **workbench** (from 4 planks) or a
  **furnace** (8 cobblestone at a workbench). Furnaces smelt in their own
  slots, see Furnaces below.
* Hold left click / the left trigger to break a block. It takes the block's
  hardness in seconds by hand, less with the right tool (see Tools).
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

[drop oak_leaves]
item = none
keep = shears              # this tool gives the block itself, no chance rolls
chance = stick 1 20%       # rolled on top of `item`, each line on its own (like loot)
chance = oak_sapling 1 5%

[natural]                  # blocks the world generates (checked by tests)
blocks = stone dirt grass

[unobtainable]             # deliberately unobtainable blocks
blocks = lava

[recipe iron_ingot]        # unique name
in = iron_ore              # shapeless inputs, "N name" for counts
out = iron_ingot           # "N name"
station = furnace          # optional block that must be within reach;
                           # "furnace" makes it a smelting recipe (one input)

[fuel]                     # smelts per fuel item
coal charcoal = 8          # several items per line
tag:wood = 0.5             # every item with a tag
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
| stone, dirt, grass, sand | terrain (stone drops cobblestone; smelt cobblestone for stone) |
| deepstone, obsidian, hellrock, ash, brimstone, bone | deep and hell strata |
| coal_ore, iron_ore, gold_ore, garnet_ore, hellfire_ore | ore veins |
| copper_ore, azurite_ore, jade_ore | ore veins (jade: single blocks in mountains above +40 m) |
| lava | unobtainable (not a holdable block) |
| oak_log, oak_leaves | oak trees on lowland grass (leaves only with shears) |
| oak/birch/pine/jungle/acacia/dark_oak/cherry saplings | 5% from their tree's leaves broken without shears (also 20% a stick; oak and dark oak 1% an apple). Planted on soil they grow into that tree after 3 to 7 minutes (game::makeTreeGrowth, SimConfig::growth) |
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
| oak/pine/birch/blackwood sign | 6 planks + 1 stick -> 3 (workbench); see [signs.md](signs.md) |
| stone_bricks | 4 stone -> 4 (workbench) |
| mossy_stone_bricks | stone bricks + oak leaves (workbench) |
| cracked_stone_bricks | smelt stone bricks |
| sandstone | 4 sand (workbench) |
| flagstones | 2 stone + 2 sandstone -> 4 (workbench) |
| cobbled_road | 2 cobblestone + 2 gravel -> 4 (workbench) |
| dirt_path | 4 dirt + gravel -> 4 (hand) |
| plaster | 2 sand + clay -> 2 (workbench) |
| timber_frame | plaster + 2 sticks (workbench) |
| timber_frame_cross | timber frame + stick (workbench) |
| hay_bale | 9 tall grass (workbench) |
| thatch | hay bale -> 4 (workbench) |
| clay_tiles | smelt clay |
| wood_shingles | 3 oak or pine planks -> 4 (workbench) |
| slate_tiles | 4 deepstone -> 4 (workbench) |
| stained_planks | 4 oak planks + coal -> 4 (workbench) |
| glass | smelt sand |
| glass_pane | 6 glass -> 16 (workbench) |
| iron_bars | 6 iron ingots -> 16 (workbench) |
| torch | coal or charcoal + stick -> 4 (hand) |
| lantern | iron ingot + torch (workbench) |
| soul_lantern | iron ingot + brimstone (workbench) |
| copper_lantern | copper ingot + torch (workbench) |
| barrel | 7 oak planks (workbench) |
| crate | 4 oak planks + 4 sticks (workbench) |
| cloth_white | 4 plant fiber (from tall grass) (workbench) |
| cloth_red / cloth_blue | white cloth + red flower / pine needles or blue dye (workbench) |
| banner | 6 red cloth + stick (workbench) |
| door, trapdoor | 6 oak planks -> 3 doors / 2 trapdoors (workbench) |
| bell | 4 gold ingots (workbench) |
| candy_grass, mint_grass, striped_mushroom, candy_mushroom_block, mushroom_stem, sugar_crystal | Candy Meadow (see [discoveries.md](discoveries.md)); sugar crystal -> 4 sugar |
| lavender_terracotta, turquoise_terracotta | Painted Mesa |
| autumn_red/gold/copper_leaves, leaf_litter | Autumn Hollow (leaves and litter only with shears) |
| sunset_sand, rose/amber/violet_glass | Glass Dunes; rose glass also by smelting sunset sand |
| travertine, travertine_aqua/yellow/rust, calcite | Rainbow Falls; calcite lines geodes |
| amethyst/citrine/rose_quartz block and cluster | Geode Pockets (crystals make dyes) |
| glow_mycelium, glowshroom_blue/magenta, glowshroom_cap_blue/magenta | Glowshroom Grotto |
| packed_ice, bubble_ice, icicle | Crystal Ice Cave |
| verdigris_bricks, cut_verdigris, verdigris_block | Verdigris Vault |
| inkstone, ink_vine, ink_pool | Ink Garden |
| glow_moss | Bone Orchard (shears) |
| obsidian_glass, molten_glass | Obsidian Glassworks (iron pickaxe) |
| sulfur_crust, sulfur_vent | Sulfur Flats |

Items that are not blocks: stick (2 planks -> 4), coal (smelt coal ore -> 2),
charcoal (smelt any log), iron and gold ingots (smelt the ore), garnet (garnet
ore, workbench), hellfire shard (smelt hellfire ore), plant fiber (tall grass -> 2).

## Furnaces

A furnace is a block with three slots: **input** (top), **fuel** (bottom) and
**output** (right). Right click it (left trigger on a pad; crouch to place a
block against it instead) to open the furnace screen: the inventory on the
left, the furnace where the recipe list usually is, with a flame (fuel left)
and an arrow (smelt progress). Stacks move with the usual clicks and buttons;
shift-click or Y sends an item to the input if it smelts, else to the fuel
slot, and from the furnace back to the inventory. Hovering an item says what
it smelts into and how long it burns.

* Every smelt takes 10 s (`SimConfig::smeltSeconds`) and turns one input
  item into the recipe's output (one ore -> one ingot, one sand -> one glass,
  one coal ore -> two coal).
* Fuel counts smelts, like Minecraft: coal and charcoal 8, logs, planks and
  wooden blocks 1.5, sticks and bamboo 0.5. A fuel item is lit only when there
  is something to cook and room in the output; a burn that has started runs
  out even if the input is taken away. Without fuel a half-done smelt cools
  down.
* Charcoal comes from smelting any log, so the first furnace can run on logs
  and planks before any coal is found.
* The server ticks furnaces (`dc/items/furnace.hpp`) whether or not anyone is
  near or the chunk is loaded, and saves them with the world in
  `<world>/furnaces.dcf` (items by name). Breaking a furnace spills its slots
  on the ground. Smelting recipes cannot be crafted from the inventory; the
  furnace's own screen shows what it does with an item.
* Protocol: `InventoryOp::OpenContainer` / `CloseContainer`; while one is open,
  slot numbers from `net::kContainerSlotBase` (64) name its slots in the usual
  `MoveSlot`, `MoveCount` and `Drop` ops. The server sends
  `ServerUpdate::containers` to the owner when the open furnace changes.

Blocks from the town and shaped-block work are listed by their planned names;
their recipes activate as soon as those blocks are registered.

## Tools

Pickaxes, shovels, axes and hoes in six materials, and shears. All are made at
a workbench: wooden tools from sticks alone (so any wood works), the rest from
their material plus two sticks (garnet tools add an iron ingot, hellfire tools
an obsidian block).

| Tier | Material | Harvests | Speed | Uses |
| --- | --- | --- | --- | --- |
| wood | sticks | stone, coal, hell rock | 2x | 60 |
| stone | cobblestone | + iron ore | 4x | 132 |
| gold | gold ingots | like stone | 12x | 33 |
| iron | iron ingots | + gold and garnet ore | 6x | 250 |
| garnet | garnet + iron | + obsidian, hellfire ore | 8x | 900 |
| hellfire | hellfire shards + obsidian | everything | 9x | 1600 |

Speeds are Minecraft's multipliers (wood 2 ... netherite 9, gold 12), and
block hardness is Minecraft's hardness times 1.5, so break times feel the
same: see [gameplay-plan.md](gameplay-plan.md), "Block hardness".

* **Break time** (`items::breakSeconds`, shared by client and server): the
  block's hardness in seconds; divided by the tool's speed with the right tool
  (pickaxe for stone and ores, shovel for soil and sand, axe for wood, hoe for
  hay and thatch, shears for leaves and cloth); three times as long when the
  block needs a better tool than the one in hand.
* **Harvest tiers**: blocks that need a tier break without it but drop
  nothing. Stone and masonry need any pickaxe, iron ore stone, gold and garnet
  ore iron, obsidian and hellfire ore garnet. Leaves break by hand but only
  shears keep them whole; otherwise they roll their chance drops.
  Soil, sand and wood drop by hand.
* **Wear**: every block that takes time to break uses one of the tool's uses
  (`ItemDesc::durability`, `ItemStack::wear`); the last use still counts, then
  the tool is gone. The hotbar shows a bar going from green to red. Wear is
  sent with the inventory and saved (`slot 3 iron_pickaxe 1 0 17`).
* **Hoes** turn dirt, grass, dirt paths, snowy grass and podzol into farmland
  (right click the top face, with air above). Each use wears the hoe. This is
  the only way to get farmland: there is no recipe, and broken farmland drops dirt.
* **Server check**: the server times hold-to-break too. Every command says
  whether attack is held (`PlayerCommand::attack`); a break is refused until
  attack has been held for 80% of the break time (less two ticks) since the
  previous break, so a modified client can't mine faster than the rules.
  `SimConfig::checkBreakTime = false` turns this off for tests that script
  edits.
* **In the hand**: every player holds the selected item, in first person at
  the bottom right of their own view and in the avatar's right hand for
  everyone else (`engine/client/src/held_item.*`, shared with weapons). Tools
  and weapons are 16x16 pixel sprites extruded one pixel thick and coloured by
  material; blocks are small cubes; other items show their icon. Holding
  attack swings it; other players' swings come from a counter in their
  `EntityState::anim` (bit 7 is reserved for drawing a bow).
* **Icons**: placeholders made from the same pixel patterns by
  `tools/texgen/make_tool_icons.py` (diagonal, like the other item icons);
  painted icons replace them.

Content keys: `[item]` takes `tool = pickaxe|shovel|axe|hoe|shears`,
`tier = wood|stone|iron|garnet|hellfire`, `speed` and `durability`;
`[mining <tool>]` lists blocks under the lowest tier that harvests them
(`hand` = no tool needed), and `[till]` maps a block to what a hoe makes of it.
An `[item]` with `block = <name>` plants or places that block without being
the block's own item (seeds plant their crop, see [farming.md](farming.md)).
Food items take `food = <points> <saturation>`, `eat_seconds`, `always_edible` and
`leftover` ([food.md](food.md)); a second `[loot <creature>]` section adds to the first.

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

## Armour

Four worn slots (36..39) and leather, iron, garnet and hellfire sets:
`docs/armour.md`.

## Ready for Diablo-style items

`ItemKind` already has tool, weapon, armor and consumable; `ItemStack::instance`
(nonzero = a unique item that never stacks) is carried on the wire, so rolled
affixes can live in a server-side instance table without another protocol
change to inventories. Durability is already per stack (`ItemStack::wear`).

## Follow-ups

* Drawing dropped items (the client has them as entities; nothing draws entities yet).
* Saving items lying in the world.
* An on-screen hotbar needs the renderer to draw the ImGui overlay (or a HUD pass).
* Furnace fuel as its own slot.
* Held items drawn from painted icons in 3D (extruding the icon's pixels) once
  the client can read icon pixels; today tools in hand use the placeholder
  pixel patterns.
