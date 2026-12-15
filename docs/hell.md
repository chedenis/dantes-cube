# The bottom of hell: fortresses and the final boss

Workstream M, Phase 4 of the parity plan. Hell has a bottom now, and someone
waits there. No portals: you dig down.

## Hell has nine circles

Hell starts at y = -512 and is cut into circles 96 m thick
(`worldgen::Generator::hellCircle`). Under the **ninth** circle (every voxel at or
below y = -1377 with the default parameters, `HellPass::abyssTop`) lies
**abyss stone**: unbreakable, all the way down. It is the floor of the world.

## No safe way down

Each circle's lowest fifth floods with lava wherever its caverns open, and
there is no prepared route through it: dig carefully, stair down, and bridge
over the lava seas. (A 64 m grid of dry rock shafts was tried in the
2026-12-15 playtest fixes and taken out again: digging straight down from
spawn should not be the answer.) Cave lava pools still stop 24 m above the
hell crust, so circle 1 is never entered from under lava.

A player who dies in lava spills their things (and experience) on the last
solid ground they stood on, if that is within 48 m, instead of into the lava.

## The Hollow King's lair

Somewhere on the abyss floor 600 to 1000 m (XZ) from the world origin, in a
direction picked from the world seed (`HellPass::lair(seed, params)`; integer
maths only, so every platform agrees). Digging straight down from spawn does
not find it: the signs in hell fortresses give its coordinates.

![The lair](images/hell_lair.png)

* A round hall 30 m in radius and 14 m high, walled and roofed with hell brick.
* A ring of lava around the inner floor, bridged at the four gates.
* Eight brick pillars with hell lanterns: cover from his fireballs.
* Hell lanterns set flush into the floor, on a 6 m grid inside the lava ring
  and 32 round the walkway, so every spot of the floor has block light 6 or
  more at head height.
* Four gate corridors (north, east, south, west), 5 wide and 6 high, each
  sealed at the far end with a brick cap: dig through one to walk in. Dropping
  in through the roof is a 14 m fall.

## The fight (`dc/sim/boss.hpp`)

The Hollow King (`hollow_king`, 400 health, 4.2 m tall, fireproof, resists
knockback) is a hostile creature like any other: he walks, chases and hits
(9 damage), and any weapon hurts him. The sim adds the rest:

* He sleeps until a player comes within 24 m of the lair's centre, then wakes
  ("The Hollow King wakes.").
* Every 6 s he throws a fan of 3 fireballs at the nearest player in the hall:
  straight, fast (14 m/s), 5 damage each. They burst on walls and never break
  blocks. Hide behind a pillar.
* Below half health he is **enraged**: volleys every 4 s, every 20 s he calls
  3 ash imps (at most 6 alive), and every 8 s he slams the ground, hurting
  (6) and throwing back everyone within 5 m.
* With nobody in the hall for 30 s he goes back to sleep, fully healed, and
  his imps vanish. Off in Peaceful.
* Killed by a player he is **defeated for good**: announced in chat, saved in
  `<world>/boss.dcb`, never made again. He drops the **Crown of the Hollow King**
  (always), 8-16 hellfire shards, garnets, gold and often a hellfire sword or
  chestplate (`[loot hollow_king]`).

Everyone near the lair sees his long health bar at the top of the screen the
whole fight, crosshair or not.

![The fight](images/hell_boss.png)

Beatable check: `dc_combat_shot --scene boss` puts the lair on the flat test
world and plays a scripted fight with a hellfire sword and no armour. The
player dies and respawns a few times and wins in about 55 s of game time.

## Hell fortresses

![A fortress keep](images/hell_fortress.png)

One chance in three per 176 x 176 m column in every circle (none within about
140 m of the lair in the ninth). A fortress has:

* A **keep**: 17 x 17 m, 10 high, hell brick (some cracked), four pillars with
  hell lanterns, a **cinder knight spawner** in the middle, one or two loot
  chests (`fortress_chest`), and a blackwood sign: "THE HOLLOW KING / sleeps
  below, / X <x>  Z <z> / Y -1376" (the lair's centre).
* Two to four **bridges** out through gates in its walls, 20-44 m long, walled,
  tunnelling through rock and standing on piers over caverns.
* A **tower** at the end of each bridge, holding a chest (`fortress_tower_chest`)
  or a spawner (ash imps, sometimes a cinder knight).

The **cinder knight** (`cinder_knight`) is the fortress guard: armoured, slow,
hits for 6, 36 health, fireproof. Besides spawners it spawns in the dark on
hell brick.

## Blocks and items

| Block / item | How you get it |
| --- | --- |
| `hell_brick`, `cracked_hell_brick` | fortress walls; smelt hellrock into hell brick |
| `hell_lantern` (light 14) | fortresses and the lair; iron ingot + brimstone at a workbench |
| `abyss_stone` | unbreakable, unobtainable |
| `spawner_cinder_knight` | breaks with a pickaxe, drops nothing |
| `hollow_crown` | the Hollow King's trophy |
| `fireball` | what his fireballs show as; nobody holds one |

Art: `tools/texgen/make_hell_art.py`. Sounds: `cinder_knight` uses the bones
voice lower; `hollow_king` has its own deep roar (`roar_*.wav`,
`tools/sfx/make_sounds.py`).

## Code

* `game/content/structures/hell.{hpp,cpp}`: `HellPass` (abyss floor, lair,
  fortresses) and the chest, sign and spawner hooks.
* `game/content/hell_blocks.{hpp,cpp}`: the blocks (registered last).
* `engine/sim/src/boss_sim.{hpp,cpp}`: the fight. `SimConfig::bossLair` comes
  from `HellPass::lair`.
* `engine/creatures/src/roster.cpp`: `cinder_knight`, `hollow_king`.
* Client: fireballs drawn as glowing tumbling cubes (`EntityView::addFireball`);
  the boss bar is `CombatView::setBoss` and `CombatHud`.
* Shots: `dc_biome_shot --structure lair|fortress` (layout lighting, not the
  in-game light), `dc_combat_shot --scene boss`.
* Tests: `tests/hell_test.cpp`.
