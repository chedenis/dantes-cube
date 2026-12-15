# Animal husbandry

Breeding, babies that grow up, pets, shearing, milk, eggs and dyes
(workstream J of the parity plan). Our own animals, not copies:

| Animal  | Where                                   | Breeds on                  | Gives                                   |
|---------|-----------------------------------------|----------------------------|-----------------------------------------|
| sheep   | meadows, flower fields, cherry groves, snowy plains, taiga | wheat     | cloth when sheared (its wool colour), 1 cloth on death |
| cow     | meadows, flower fields, forests, savanna, swamps | wheat                      | milk into an empty copper bucket, leather |
| chicken | (existing)                              | wheat seeds                | an egg every 5-10 minutes                |
| duck    | (existing)                              | wheat seeds                | an egg every 7-13 minutes                |
| rabbit  | (existing)                              | carrot, golden flower      |                                         |
| fawn    | (existing)                              | wheat, apple               |                                         |
| fox     | taiga, snowy plains, forests, birch forests | glowberry, raw/cooked chicken and rabbit | tameable pet that guards     |
| cat     | one stray per town; meadows, flower fields | raw/cooked fish            | tameable pet                             |

## How it plays

Right-click (use) an animal within 5 m with the crosshair on it:

- **Shears** take the fleece: 1-3 cloth of its colour fall, the shears wear.
  The fleece regrows in 90 s.
- **Empty copper bucket** on a grown cow: a milk bucket.
- **Dye** on a sheep: its wool turns that colour (white, red, blue, yellow,
  pink, purple, green, black). Dyes come from flowers, bone, coal and cactus.
- **Its food**: a grown animal that has rested goes into love mode (a heart
  floats above it, 30 s). Two in love find each other and make a baby. Parents
  rest 5 minutes before breeding again. Babies are half size with big heads,
  follow a grown one of their kind, and grow up in 20 minutes (15 for rabbits);
  each feed takes a tenth off.
- **Taming food** on a wild fox or cat: a one in three chance to tame it. A new
  pet sits. Use it with anything else (or an empty hand) to make it stand or
  sit. A standing pet follows its owner, and appears next to the owner when
  left more than 20 m behind. Foxes guard: they bite whatever hurts their owner
  and whatever their owner attacks. Pets eat their breeding food to heal.
- Holding an animal's food makes nearby ones of that kind follow you (10 m).

A press used on an animal is spent: it doesn't also start a bow or eating.

## Code

- Data: `creatures::Husbandry` per archetype (`catalog.hpp`): items by name,
  so creatures never link items. Roster in `engine/creatures/src/roster.cpp`.
- Animal side: `CreatureSystem::feed / toggleSitting / shear / milkable / dye /
  drainLaid / savePersistent / restore`; behaviours Follow, Mate, Sit, Guard in
  `brain.cpp`; per-creature `Life` (age, owner, love, cooldowns) in
  `system.cpp`.
- Player side: `engine/sim/src/husbandry.{hpp,cpp}` turns the use press into
  those calls, drops cloth and eggs, and saves kept creatures to
  `<world>/creatures.dck`.
- Pets know their owner by `ownerKey`, a hash of the player name, so they
  stay theirs across sessions. Tamed, bred and fed animals are persistent:
  never despawned, kept while their chunk is unloaded and saved with the world.
- Wire: `EntityState::growth` (0..255) and `creatureFlags` (tamed, sitting,
  in love, sheared), protocol v12. The client scales babies, hides fleece,
  poses Sit and draws the love heart (`entity_view.cpp`).
- Art: `tools/texgen/make_husbandry_art.py` (cloth colours, egg, milk bucket,
  dyes; idempotent). Sounds: `tools/sfx/make_sounds.py` (baa, moo, yip, meow).

Picture: `creature_gallery --farm` writes `farm.png` and `pets.png`.

## Later

- Milk clears status effects once potions land (milk is already drinkable; eggs fry into fried_egg).
- Pet commands beyond sit, leads, name tags, pet beds.
- New animal models through the Tripo pipeline (as for townsfolk figures).
