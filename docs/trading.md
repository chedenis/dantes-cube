# Trading and the town guardian (workstream K)

Townsfolk buy and sell for **jade**. Every settlement also has a **moss guardian**
that keeps monsters out of town.

## Playing

* Right click (pad: LT) a townsperson within reach to open the trade screen. The
  recipe list is replaced by their offers: price (one or two stacks) `->` goods.
  Offers you can't pay for, or that are sold out, are dimmed.
* Click / A buys once; shift-click / Y buys as many times as the price allows
  (up to the offer's remaining uses). The price is taken from anywhere in the
  inventory; there are no input slots. A trade whose goods won't fit is refused
  and nothing changes.
* Each offer sells out after its `uses` (default 12). A villager restocks
  `SimConfig::tradeRestockSeconds` (600 s) after its last trade.
* Villagers sleep at night in the bed nearest their front door; you can't trade
  with a sleeping villager. Walking away, the villager despawning or falling
  asleep closes the screen.

## Professions

Professions are data: `[profession <name>]` sections in
`game/assets/data/content.dcc` (`title`, `workstation`, `offer = a N [+ b M] -> c K [uses U]`).
Towns build shops round the plaza (3 in a hamlet, 5 in a village, 7 in a town),
each a striped market awning on four posts with the trade's workstation at the back,
a crate counter in front and a sign on the awning naming the trade. Townsfolk sleep in
the bed of their own house at night; by day (daylight >= 0.5, `Behaviour::Work`) each
shop's keeper walks to the spot between workstation and counter and stands there facing
the customer side (or the nearest player). Shops are POIs `Shop` (keeper's spot, sent to
creatures as `Market`) and `Counter` (customer spot, `Other`); `CreatureSystem` hands
each shop to the nearest villager without one (`CreatureInfo::hasWork/work`).
A villager's profession is the workstation nearest its shop spot (±2 blocks), or for a
villager with no shop the nearest within ±5 of its home door; with none nearby it gets
the profession that has no workstation (peddler). Workstations:
hay bale (farmer), furnace (smith), workbench (carpenter), campfire (cook),
bookshelf (librarian), brewing stand (alchemist: sells potions), cartography table (cartographer: maps,
compasses, clocks, spyglasses; crafted from 2 paper + 4 oak planks, block added by
`game/content/trading_blocks.cpp`, art by `tools/texgen/make_trading_art.py`).
Goods can come enchanted: `offer = 12 jade + 1 book -> 1 enchanted_book enchant mend 1 uses 2`
(names from docs/enchanting.md, up to four `name level` pairs). The librarian sells
enchanted books, and is the only source of Mend.
A profession whose workstations don't exist in this build is skipped with a
warning; offers naming unknown items are skipped too.

## Code map

| Piece | Where |
|---|---|
| Offer/trader rules (`trade`, `canAfford`, `restock`, `tickTrader`) | `engine/items/include/dc/items/trading.hpp`, `src/trading.cpp` |
| `[profession]` parsing | `engine/items/src/content.cpp` |
| Wire: `InventoryOp::OpenTrade/Trade`, `ContainerKind::Trader`, `TradeOfferState` | `engine/net/include/dc/net/protocol.hpp` |
| Trader state per villager entity, reach, restock (not saved) | `engine/sim/src/sim.cpp` |
| Sleep behaviour, guardian hunting | `engine/creatures/src/brain.cpp`, `system.cpp`, `roster.cpp` (`moss_guardian`) |
| Shops (`buildShop`), bed POIs in houses | `game/content/towns/templates.cpp`, placement in `towns.cpp` |
| Shopkeeper assignment, `Behaviour::Work` | `engine/creatures/src/system.cpp` (`assignShops`), `brain.cpp` |
| Trade screen | `game/client/inventory_ui.cpp` |

## Town guardian

`moss_guardian` (Temperament::Guardian, kind Npc so players can't hit it), one per
settlement, homed at the plaza. It hunts the nearest monster inside the town
(home radius + 8 m) and never attacks players or townsfolk.
