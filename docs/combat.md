# Combat

Diablo-flavoured fights on top of the creature module. The server decides
every hit; clients predict swings and draws and draw the feedback.

## Controls

| Action | Mouse | Gamepad |
| --- | --- | --- |
| Attack (hold to keep swinging) | left click (`Action::Break`) | right trigger |
| Draw a bow, release to shoot | right click (`Action::Place`) | left trigger |

Left click attacks when a creature is under the crosshair in front of the
block there (`pickEntity`), or when nothing is targeted; otherwise it mines.
Holding a bow, right click never places a block.

## Weapons (`game/assets/data/content.dcc`)

`[item]` keys: `weapon` (sword, axe, club, bow), `damage` (min-max, rolled
per hit), `cooldown` (seconds between swings; bows: seconds to full draw),
`reach` (m), `knockback` (m/s), `arc` (degrees: > 0 cleaves every target in
the arc), `ammo` (bows; defined before the bow), `durability`.

* Swords: quick, hit the one target under the crosshair (with ~10 degrees of aim assist).
* War axes: slow, cleave up to 4 targets in a 110-120 degree arc.
* Clubs and maces: slow, huge knockback.
* Hunting bow: draw 0.9 s; speed, damage (x draw squared) and knockback grow with the draw; uses one arrow.
* Bare hands (and non-weapons): `items::kFistStats`, 1 damage.

Tiers: wood, stone, iron, garnet, hellfire. Every weapon and arrows have a
recipe (`CombatContent.EveryWeaponAndArrowIsCraftable`). Arrows come from
feathers (chickens, ducks) or plant fibre.

## Server (`engine/sim/src/combat.*`)

* Melee runs per command after movement while `PlayerCommand::attack` is held
  and the cooldown is ready. A swing that reaches nothing costs nothing.
  Blocks between the eye and the target stop the blow. Villagers (`Npc`) are
  never hit; players only with `SimConfig::pvp`.
* Bows: `PlayerCommand::use` held draws (`PlayerInfo::drawSeconds`); the first
  command without it fires. The client latches a release shorter than a tick.
* Arrows (`EntityKind::Projectile`) fly under `SimConfig::arrowGravity`, hit
  creature boxes, stick in blocks for `arrowStuckSeconds`.
* `CreatureSystem::hit` applies damage, knockback (less `knockbackResistance`)
  and a 0.3 s stagger; hostiles turn on whoever hurt them, even from range.
* Monster hits knock the player back (`ArchetypeDesc::attackKnockback`) and
  give `hurtImmunitySeconds` of grace against other monster hits.
* Kills count in `PlayerInfo::kills` and drop `[loot <creature>]` items
  (`drop = item [n or min-max] [chance%]`). Deaths without a player killer drop nothing.

## Monsters

Darker with depth: `gloomling` (stone caves, packs of 2-4, 8 health),
`bone_knight` (deep caves, 24 health, half knockback), `ash_imp` (hell).

## Client

* `CombatView` (`engine/client/src/combat_view.*`): floating damage numbers
  (gold on monsters), hurt flash, predicted cooldown and draw, crosshair target.
* `game/client/combat_hud.*`: hearts above the hotbar (shake when hit, pulse
  when low), air bubbles over the food while under water, red edge vignette,
  weapon cooldown / bow draw / eating bar under the crosshair (fists and tools
  show no cooldown bar), and the
  target's name and health bar at the top.
* Held weapons use the shared held-item renderer (`held_item.*`); bows have a
  raised draw pose. Arrows are drawn as small boxes.

## Capture

`dc_combat_shot [--scene melee|bow|mixed] [--third-person] --out DIR` plays a
scripted fight on a flat world with the game's content and HUD and writes PNGs.

## Fall damage

Players take Minecraft's fall damage: one point (half a heart) per metre fallen
past 3 m, rounded up, so a 4 m drop costs 1 and a 10 m drop costs 7. The sim
tracks the highest feet height since the player last stood on the ground;
landing in water, holding a ladder or slow falling resets it. A player is only
tracked after touching the ground once since joining, respawning or a teleport,
so the spawn drop and `/tp` never hurt. The `fallDamage` game rule turns it off.
Plain armour does not soften it (as in Minecraft); Featherfall and Guard
enchantments on worn armour do, through the same armour path as other damage.
