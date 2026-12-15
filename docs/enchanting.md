# Experience, enchanting, anvils and smithing

Workstream I of the parity plan: experience points and levels, the enchanting
table, the anvil, the grindstone and the smithing table. Minecraft's rules and
numbers, our own names (garnet = diamond, hellfire = netherite, azurite = lapis).

![The enchanting table screen](images/enchanting_table.png)
![The anvil screen](images/anvil.png)

## Experience

* Rules in `dc/items/enchant.hpp` (pure, unit tested). Minecraft's curve: level
  0-15 needs 2L+7 points for the next, 16-30 5L-38, then 9L-158.
* The sim keeps `PlayerInfo::xp` (total points) and sends `EntityState::xpLevel`
  and `xpBar` (0..255 to the next level). The HUD draws a thin green bar under
  the hotbar and the level beside it (game/client/combat_hud.cpp).
* Sources, as experience orbs (`EntityKind::XpOrb`, `count` = points) that fly to
  players within 7 m and are picked up at 1 m; they vanish after 5 minutes:
  * killing: monsters 5, animals 1-3, or `xp = min max` in the creature's `[loot]` table;
  * mining: `xp = min max` on a `[drop]` rule (coal 0-2, garnet 3-7, azurite 2-5,
    jade 3-7, brimstone 1-5); none with Gentle;
  * smelting: `xp = 0.7` on a smelting recipe, given when the output is taken
    (fractions carry over);
  * the grindstone, for the enchantments it strips.
* Dying (without keepInventory) drops 7 points per level, at most 100, and the rest is lost.
* Saved in players.dcp as `xp <points> <enchant seed>`.
* `/xp [add] <points>`, `/xp [add] <levels>L` and `/xp query` (cheat) for testing.

## Enchantments

| Name | Minecraft | Max | On |
| --- | --- | --- | --- |
| Keen | sharpness | V | melee weapons |
| Slayer | smite (all monsters) | V | melee weapons |
| Gust | knockback | II | melee weapons |
| Plunder | looting | III | melee weapons |
| Draw | power | V | bows |
| Recoil | punch | II | bows |
| Endless | infinity | I | bows |
| Swift | efficiency | V | tools |
| Gentle | silk touch | I | tools |
| Bounty | fortune | III | tools |
| Guard | protection | IV | armour |
| Emberward | fire protection | IV | armour |
| Arrowward | projectile protection | IV | armour |
| Featherfall | feather falling | IV | boots |
| Gills | respiration | III | helmets |
| Bramble | thorns | III | armour |
| Sturdy | unbreaking | III | anything that wears |
| Mend | mending (treasure: never from the table) | I | anything that wears |

Conflicts: Keen/Slayer, Gentle/Bounty, Endless/Mend. Protection enchantments add
up (Guard 1 per level, the others 2 per level against their kind), capped at 20
= 80 % less damage, after armour. Items carry up to four enchantments
(`ItemStack::enchants`, sent in `SlotState`), saved in slot lines as
` ench keen 3 sturdy 1 rc 2` (rc = anvil prior work). Enchanted items get a
violet glint in the inventory and list their enchantments under the name.

## Enchanting table

Crafted from a book, 2 garnet and 4 obsidian. Put an item (or a book) on top and
azurite below; three offers appear with a level requirement and one enchantment
they will give (the hint). Offer N needs that level, and spends N levels and N
azurite. Bookshelves (6 planks + 3 books) in the 5x5 ring around the table, on
the table's level or one up, with air between, raise the offers up to 15 shelves
(costs up to 30). Offers stay the same until the player enchants something.
Item enchantability comes from `enchantability = N` in content.dcc (wood 15,
stone 5, iron 14 / 9 armour, gold 22 / 25, garnet 10, hellfire 15, leather 15).

## Anvil, grindstone, smithing table

* **Anvil** (31 iron ingots): left + right -> output, costs levels.
  * Repair with material (`repair = iron_ingot` or `tag:planks`): 25 % per item, 1 level each.
  * Two of the same item: wear added up + 12 %, enchantments merged.
  * An enchanted book adds its enchantments (half price).
  * Every anvil use doubles the item's prior-work penalty (2^n - 1 levels);
    40 or more is "Too expensive!".
* **Grindstone** (2 sticks, a stone slab, 2 cobblestone): strips all
  enchantments (an enchanted book becomes a plain book) and resets the prior-work
  penalty, giving back some experience; two of the same item combine their wear
  (+5 %).
* **Smithing table** (2 iron ingots + 4 planks): garnet gear + 2 hellfire shards
  -> the hellfire piece, keeping enchantments and the share of wear. Hellfire
  gear is no longer crafted at the workbench.

Station screens open on right click (crouch to place against them). Their slots
live with the player while open and go back to the inventory (or the ground)
when the screen closes, like Minecraft.

## Known gaps

* Featherfall has nothing to act on until fall damage exists.
* Anvils never wear down and there is no renaming.
* Mend only comes from loot and trades (workstreams K and M should offer it).
* Furnace saves keep only item, count and wear (chests keep enchantments; use
  `items::encodeStackExtras` there to keep enchantments).
