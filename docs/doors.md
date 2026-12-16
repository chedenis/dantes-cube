# Doors

Doors that open and close. Interface: `dc/world/doors.hpp`.

## Blocks

A door kind is sixteen block ids registered in one run by
`world::addDoorFamily(registry, name, bottomTexture, topTexture, hardness)`:

| id offset | name | part |
|---|---|---|
| 0-3 | `<name>`, `_east`, `_south`, `_west` | closed bottom (the item and family) |
| 4-7 | `<name>_top...` | closed top |
| 8-11 | `<name>_open...` | open bottom |
| 12-15 | `<name>_open_top...` | open top |

All sixteen are thin panels (`BlockShape::Ladder`, not climbable, cutout) in
the one family, so breaking any part gives the door item back. A door is
indexed by its **closed** facing: closed, the panel hangs on the side of the
voxel opposite that facing, like a ladder, and is solid. Open, the panel turns
a quarter onto the next side (closed North, open panel on the West side) and is
not solid, so players, creatures and swimmers pass. `world::DoorTable` finds
every door kind in a registry by that layout and answers `part`, `variant`,
`toggled`, `partner` and `partnerDy`.

Game content registers one kind, `oak_door` (textures `door_bottom` /
`door_top`, hardness 4.5 = Minecraft 3 x 1.5, axe), after every other block so
older ids keep their numbers. Recipe: 6 oak planks make 3 doors at a
workbench.

## Using them (sim and client)

* **Place** the door item on a solid block: it turns by the view alone (like
  stairs: the panel goes on the far side of the voxel, facing the player),
  whatever face was clicked, and sets the top half above. Refused when the
  cell above is not air or a fluid, the block below is not solid, or a player
  stands in either cell.
* **Right-click** either half (not crouching; with anything in hand) opens or
  closes both. The client turns the clicked half at once; the server sends
  both. A door does not close on a player standing in its doorway.
* **Break** either half: the other half goes too, and one door drops.

The other half travels as a side edit in the same tick (like bone meal).

## Where they appear

* **Town houses**: the front doorway has an oak door left open, so villagers
  come and go (they don't open doors; a door a player closes stays closed).
* **Shipwrecks**: the crew quarters' and the stern cabin's doors are oak doors
  left open.

## Not done

* **Trapdoors**: a closed trapdoor is a thin panel at the top or bottom of a
  voxel that swings up against a side. `BlockShape` has no top-of-cell panel
  (`Carpet` lies only at the bottom), and shapes are a frozen interface, so
  trapdoors need a header change first (a `Trapdoor` shape, or `top` on
  `Carpet`). Left for a follow-up.
* A door whose ground is dug away stays standing; Minecraft pops it.
* Iron doors (redstone) and other woods' doors.
