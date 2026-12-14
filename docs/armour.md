# Armour

Workstream C of `docs/gameplay-plan.md`. Four worn slots, four sets, damage
reduction on the server, armour drawn on every player's avatar, and an armour
column in the inventory screen that works with the mouse and the controller.

![Bare, leather, iron, garnet and hellfire](images/armour-sets.jpg)

## Sets

Defense works like Minecraft's (same half-heart scale: players have 20
health). Costs are helmet 5, chestplate 8, leggings 7, boots 4 of the
material, at a workbench.

| Set | Material | Head / chest / legs / feet | Total | Toughness (each) | Durability (chest) | Extra |
| --- | --- | --- | --- | --- | --- | --- |
| Leather | `leather` | 1 / 3 / 2 / 1 | 7 | 0 | 80 | |
| Iron | `iron_ingot` | 2 / 6 / 5 / 2 | 15 | 0 | 240 | |
| Garnet | `garnet` | 3 / 8 / 6 / 3 | 20 | 2 | 528 | |
| Hellfire | `hellfire_shard` | 3 / 8 / 6 / 3 | 20 | 3 | 592 | 20% fire protection per piece (80% for the set) |

Item names: `leather_cap`, `leather_tunic`, `leather_trousers`,
`leather_boots`; `<material>_helmet`, `_chestplate`, `_leggings`, `_boots` for
iron, garnet and hellfire. Durability is Minecraft's: piece factor (helmet 11,
chest 16, legs 15, boots 13) times material factor (5, 15, 33, 37).

Leather: fawns drop 0-2 `leather`; rabbits drop 0-1 `rabbit_hide`, and 4 hides
make 1 leather by hand.

## Damage rules (`dc/items/armor.hpp`)

    points = clamp(defense - 4 * damage / (toughness + 8), defense / 5, 20)
    damage * (1 - points / 25)

* Applies to hits: creatures, melee and arrows. Falls, drowning and
  suffocation go straight through.
* Lava and fire are cut by fire protection only (hellfire).
* Every hit wears each worn piece by `max(1, damage / 4)`; a piece that wears
  out breaks and its slot empties.
* The fraction left after the cut is carried per player, so many small hits
  still add up (full iron takes 19 from ten 4-damage hits instead of 40).

## Slots and the inventory screen

Inventory slots 36..39 (`items::kFirstArmorSlot`, `armorSlot()`) are head,
chest, legs and feet. They are worn gear, not storage: `add`, `count`,
`remove` and crafting only see slots 0..35, and moves refuse anything that
would leave an armour slot holding the wrong thing. They save with the player
(`players.dcp`) and replicate with the inventory; other clients see them
through `EntityState::armor` (protocol v6).

![Armour column](images/armour-inventory.png)

* Mouse: drag a piece onto its slot (others are refused), shift-click a piece
  to put it on or take it off.
* Controller: left from the first column moves the frame into the armour
  column; Y puts on or takes off.
* In the world: use (right click / RT) with a piece in hand puts it on,
  swapping out what was worn.
* The armour total shows over the column; the HUD shows a row of shields over
  the hearts while anything is worn (one shield per 2 points).

## On the avatar (`engine/client/src/armor_view.*`)

The player model is a static mesh, so armour is a set of boxes fitted around
it (measured from `my_dude.glb`) and posed with the avatar's model instance:
helmet over the crown and back of the head (face and beard stay visible),
breastplate with pauldrons, tassets with leg guards, boots that step with the
feet the same way `model.vert` steps them. Solid-colour world quads in the
material's colour, shaded per face with darker trim; hidden in your own view in
first person like the body. `avatar_gallery` writes `armour.png`,
`armour_back.png` and `armour_closeup.png`; `dc_demo_capture --wear ITEM`
starts every player wearing a piece.

Icons are placeholders painted from held-item sprites (`dc_item_icons`); the
item art thread can paint real ones over `game/assets/textures/blocks/<item>.png`.

## Follow-ups

* Armour boxes are fitted to the dwarf; another avatar model needs its own fit
  (or a rigged model with attachment points).
* Painted icons and textured armour instead of solid colours.
* Knockback resistance for hellfire, enchantment-style affixes on unique gear
  (`ItemStack::instance`).
