# Storage and furniture (workstream E)

Chests, barrels, beds, buckets, carpets and paintings. Minecraft-survival
parity with our own look (art: `tools/texgen/make_storage_art.py`, see
[textures.md](textures.md)).

## Chests and barrels

* Blocks: `chest` (new, full block, axe, hardness 3.75) and the town `barrel`.
  The content file's `[storage]` section names them (`chests = chest`,
  `barrels = barrel`).
* Use (right click / RT, not crouching) opens one through the furnace's generic
  container protocol: `InventoryOp::OpenContainer`, slots from
  `net::kContainerSlotBase`, `ContainerKind::Chest` snapshots to the owner.
  27 slots. Two chests side by side open as one 54-slot double chest
  (`sim::chestPartner`: mutual first neighbour in the order -X, +X, -Z, +Z, so a
  third chest in a row stays single); the lower x / z half comes first.
  Barrels never pair.
* The sim keeps slots by voxel (`engine/sim/src/chests.*`), forgets empty
  closed ones, saves non-empty ones to `<world>/chests.dcc` (text, items by
  name). Breaking a chest spills only its own half.
* Screen: the chest grid sits above the player's inventory (recipe list hidden),
  "Chest" / "Large chest". Mouse and controller both work as on the furnace
  screen; Y / shift-click quick-moves between chest and inventory.

## Beds

* `bed_red`, `bed_blue`, `bed_white`: one block, half height (slab shape),
  3 cloth + 3 oak planks at a workbench. `[beds]` section.
* Use (any item in hand, not crouching) makes it the spawn point
  (`PlayerInfo::hasBed/bed`). From sunset on the player also falls asleep
  (`sleeping`, until they move or jump); when every player has slept for 3 s
  the clock jumps to sunrise (`Sim::setTimeOfDay(0)`). Death respawns beside the bed (first free side with solid ground,
  else on top); if the bed is gone the player goes to the world spawn and the
  bed is forgotten. Saved in `players.dcp` (`bed x y z`).

## Buckets

* `copper_bucket` (empty, stacks to 16), `water_bucket`, `lava_bucket`
  (stack 1). `[buckets]` section. Never crafted full.
* An empty bucket scoops the water or lava source under the crosshair (the
  client casts a second ray that stops at sources); a full one pours a source
  in front of the clicked face into air or flowing fluid, and the fluid sim
  takes it from there. Both go over the wire as `EditKind::Place` with
  `block = kAir` (like a hoe).

## Decor

* Carpets `carpet_red/blue/white`: `BlockShape::Carpet`, a 1/8 m cloth layer
  (2 cloth -> 3 carpets, shears or hand).
* Paintings `painting_meadow/sea/peaks/sunset`: thin panels hung out of the
  clicked wall (ladder shape, not climbable; four facings per family). 8
  sticks + white cloth + flower_gold / blue_dye / snow / flower_red.
* Item frames are not in yet.
