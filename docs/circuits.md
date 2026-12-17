# Circuits

Wires, switches, one logic block, lamps, pistons and hoppers. Interface:
`dc/world/circuits.hpp`; server rules: `engine/sim/src/circuit_sim.*`.

**Power is plain on/off.** There is no signal strength, no distance limit, no
"which way does this wire point" rule and no repeaters. A wire carries power to
everything it visibly touches, and every piece shows whether it is on.

## Blocks

| Item | How it works | Recipe |
|---|---|---|
| Wire | Lies on top of a block. Joins wires beside it, and one step up or down (a strip climbs the wall). Glows bright yellow when on. Breaks if its floor goes. | 1 brimstone dust -> 4 |
| Lever | On the floor; right-click throws it (the handle leans the other way, the knob lights). | stick + cobblestone |
| Button | On the floor; right-click presses it for 1 second. | stone |
| Pressure plate | On while a player, creature or dropped item stands on it (and half a second after). | 2 stone |
| Power block | Always on. Glows a little. | 9 brimstone dust (and back) |
| Logic block | ONE item with three modes, each its own shape (below). Right-click switches mode. | 3 stone, 2 brimstone dust, copper ingot -> 2 |
| Lamp | Lit (light 15) while powered. | 4 glass, 4 brimstone dust, copper ingot |
| Piston / sticky piston | Pushes up to 12 blocks one step while powered; a sticky one pulls the block back. | 3 oak planks, 4 cobblestone, iron ingot, brimstone dust; sticky = piston + 2 bone meal (bone glue) |
| Hopper | 5 slots. Pulls one item every 8 ticks from the container above (or items lying on it) and pushes one into the container its spout points at. Stops while powered. | 5 iron ingots + chest |

Doors are circuit parts too: power opens them, losing power closes them. Only a
change in power moves a door, so a door opened by hand stays open until its
power changes.

## Who powers what

* **Sources**: a lever that is on, a pressed button or plate, a power block,
  and a logic block's output while it is on.
* **A wire network** is all wires joined to each other. It is on when any of
  its wires has a source beside it, lies on a power block, or has a logic
  output pointing at it.
* **Things that use power** (lamps, doors, pistons, hoppers) are on when a
  source touches any side, a logic output points at them, or an on wire lies
  beside them or on top of them.

## The logic block

The arrow on the floor plate at the front is the output; the small arrows
at the back and sides are inputs. Each mode has its own colour, outline and
label, so you can read it from across the room:

| Mode | Shape | Colour | Reads | Output on when |
|---|---|---|---|---|
| AND | a "D": flat back, round front | blue | back, left, right | every connected input is on (at least one connected) |
| OR | a shield: two horns at the back, pointed front | gold | back, left, right | any input is on |
| NOT | a low triangle with a raised bubble at the tip | red | back only | the back input is off |

An input side is "connected" when a wire, a source or another logic block's
output is there; empty sides don't count. A logic block takes 0.1 s (3 ticks)
to react, so a NOT whose output loops back to its input blinks like a clock.
When on, the top lights up and the output pin glows.

Placing: the output points away from you. Levers throw away from you. Pistons
face you (up or down when you look steeply down or up). A hopper's spout
points into the block you clicked, or down when placed on top of a block.

## Pistons

A powered piston pushes the row in front of it one block: up to 12 movable
blocks. Plants, wires and other non-solid blocks in the way are broken (they
drop). Containers, signs, beds, spawners, doors, hoppers, unbreakable blocks
and extended pistons don't move, and stop the push. Players standing where a
block is pushed ride along (an upward piston lifts you). Losing power pulls the
head back; a sticky piston also pulls back the block touching its head.
Breaking the head retracts the piston (the head drops nothing).

## Hoppers

Hoppers share the chests' storage and save (`chests.dcc`), so they open like a
barrel (5 slots). Into a furnace: from above into the input, from the side into
the fuel. Out of a furnace: from the output. Hoppers chain.

## Server rules (determinism)

Event driven: only cells near a change are looked at. Each tick: buttons and
plates update, logic blocks due this tick re-read their inputs, then dirty
cells re-power their wire networks and the things they touch. Changes that
feed other circuits are handled on the next tick, so a tick never loops.
Everything is processed in sorted voxel order. State lives in the block ids
(wire on/off, lever thrown, logic mode and output, lamp lit, piston extended),
so it saves and replicates with the world. Button timers and plate holds
restart when a chunk loads (every circuit block in it is looked at again).

## Not done yet

* Wall-mounted levers and buttons (they sit on the floor).
* Observers, comparators-like item counting, droppers/dispensers, rails.
* Pistons moving containers (with contents) or pushing creatures.
