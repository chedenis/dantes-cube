# Creatures, animals and NPCs

Module `engine/creatures` (`dc::creatures`). The server owns every creature; clients
only see `net::EntityState` rows and draw them.

## Flow

1. `Sim` builds a `CreatureSystem` from `SimConfig::creatures` and ticks it each
   sim tick after chunk streaming, passing one `Observer` per player.
2. `CreatureSystem::tick` (EnTT registry inside):
   freeze far creatures / despawn beyond `despawnRadius` -> natural spawning
   (`spawnAttemptsPerTick`, per-category caps per player) and settlement villagers (plus plaza chickens; townsfolk models in [townsfolk.md](townsfolk.md))
   every 40 ticks -> neighbour grid -> staggered "think" (each archetype has
   `thinkHz`) -> path requests within `pathNodeBudgetPerTick` -> movement,
   hazards, attacks, animation state.
3. `appendStates` writes `EntityState` rows (kind Creature / Npc / Monster,
   archetype id, variant, anim, health). The Replicator filters by interest; an
   entity missing from an update is a despawn.
4. Client: `EntityView` interpolates snapshots (~100 ms behind), poses each
   archetype's box model (`poseModel`) and hands `render::EntityBox`es to
   `Renderer::setEntityBoxes`. The Vulkan renderer draws them as instanced,
   rotated, depth-tested boxes with the same fog as terrain. Remote players use
   `playerModel()`; dropped items are small spinning cubes.

## AI

Utility AI: each `Behaviour` (Idle, Wander, Graze, Flee, Hide, Roost, Visit,
Socialize, GoHome, Hunt, Attack, Escape) scores the situation, multiplied by the
archetype's weight, plus a little noise and inertia for the current goal. The
winner picks a target; walkers get an A* path over the voxel grid (8 directions,
step up 1, drop up to 3, swim if allowed, lava never; partial paths when the node
cap is hit). Swimmers and fliers steer in 3D (seek + flocking for `schools`,
containment probes keep them in their medium).

Passive animals are calm around players, like farm animals: a player walking
right up to a rabbit or deer is no reason to run, so they keep wandering,
grazing and glancing at the player. Only being hurt makes them `Flee`, for the
3 s of panic after the hit, running about `fearRadius + 4` m from the blow.
Animals with a `Hide` weight (hedgehogs, pufferfish) still curl up when a
player is within `fearRadius`, since that keeps them in place.

Adding a hostile hell monster: add an `ArchetypeDesc` with `kind = Monster`,
`temperament = Hostile`, Hunt/Attack weights, a `SpawnRule` with category
`Monster` and the hell strata, and a model. Append it to the end of
`roster.cpp`: archetype ids are wire ids and must never be reordered.

## Bodies

Creatures do not walk through each other or through players. After movement
each tick, every active creature is an upright cylinder (feet at its position,
radius `ArchetypeDesc::bodyRadius`, or `halfWidth` when that is 0) and players
are immovable cylinders (0.3 m, 1.8 m). One spatial hash finds touching pairs
(`engine/creatures/src/bodies.cpp`); each overlap is resolved 60% per tick,
shared by mass, so crowds spread smoothly instead of jittering. Pushes go
through the voxel `moveBox`, so walls always win, and fish and bats are never
shoved out of their water or air. Walkers that meet head-on also step to
their right, so they slide past instead of stalling. Townsfolk use a 0.45 m
body (their figures are ~1.2 m across) while keeping a 0.3 m world box that
fits doors. Players are not pushed back by creatures (that would fight client
prediction); they shove creatures aside instead.

## Spawning

Rules per archetype: category, strata, ground / nearby blocks, y range, depth,
sky or cover, group size, weight. Caps per player per category are in
`CreatureConfig::capPerPlayer`. Villagers come from a `SettlementSource`
(`SimConfig::settlements`, provided by the towns content) and stay near their POIs.
Creatures are not saved; they respawn naturally.

## Art direction

Surface animals are bright with big eyes. Deeper creatures get darker palettes
and glowing eyes or lures (anglerfish, cave newt, ember eel, ash imp).

Fish by water: minnows anywhere; trout (and catfish in swamp, jungle, dark
forest and savanna) in inland lakes; salmon schools in the sea and cold lakes;
reef fish, angelfish and seahorses near coral (seahorses also by seaweed);
pufferfish, jellyfish and the big, slow manta ray (6+ m deep, ocean only) in
the open sea; glowing lanternfish schools in cave water 20 m down and deeper;
anglerfish deeper still. Salmon drop `raw_salmon`, the rest `raw_fish`.
Swimmers also get a side-on close-up in the gallery (`NN_<name>_side.png`).
`tools/creature_gallery` renders every archetype offscreen:

    build/system-deps/bin/creature_gallery --out /tmp/gallery --anim walk --frames 24

## Damage

`Sim::damagePlayer(player, amount, cause)` is the single entry point for player
damage (creatures, drowning, lava, falls). At 0 health the player respawns at
the spawn point with full health and `deaths` increments.
