# Agent play: coordinates HUD, state, commands, routes, stuck recovery

Tools for anyone (a person, a test or an AI) who plays the game without hands
on the keyboard: where am I, what is around me, how do I get there, and what
went wrong when I didn't.

Code: `game/agent/` (headless library `dc::game_agent`), `game/client/agent_input.*`
(the game window), `tools/agent_play/` (`dc_agent`), `engine/render/src/hud_text.*`
(HUD font). Tests: `tests/agent_test.cpp`.

## Coordinates

Right-handed, +Y up, 1 block = 1 metre. **North is -Z, east is +X, south is +Z,
west is -X.** A block's coordinates are its minimum corner, so the player at
X 12.4 stands in block 12. Chunks are 32 blocks a side (`chunk = floor(block / 32)`).
Headings are degrees clockwise from north: 0 N, 90 E, 180 S, 270 W. Pitch is
degrees up (+) or down (-). Sea level is Y 0; the world goes down into hell.

## The HUD

Top-left of every view, in every build (no ImGui needed: the renderer draws
it as screen-space lines with a 5x7 pixel font, scaled with the view height):

```
X 12.4  Y 64.0  Z -5.7   block 12 64 -6   chunk 0 2 -1
Facing NE 45   pitch -10   swimming in water
Standing on grass
```

**F3** cycles compact, detailed (adds what the crosshair is on, health, air,
deaths, speed) and off. `--no-hud` starts with it off. With an agent driving,
a last line shows what it is doing. Against a remote server only position and
facing are shown (the client has no server state for the rest).

## Commands

One per line; `#` starts a comment; `~` makes a coordinate relative to the
player's cell (`goto ~10 ~ ~-4` = ten east, four north, same level).

| Command | Does |
| --- | --- |
| `goto X Y Z` | walk, jump, swim, drop, dig or pillar to the cell whose feet are at X Y Z (a ground block or a cell a little off is corrected to the standable cell above or below) |
| `near X Y Z [R]` | go until within R metres (default 3) |
| `dig X Y Z` | break that block, walking into reach first |
| `place X Y Z` | place the selected block there, against any visible neighbour face |
| `digdown N` | dig straight down N blocks |
| `look YAW PITCH` | face a heading and pitch in degrees |
| `face X Y Z` | look at a point |
| `jump`, `wait S`, `say TEXT` | as written; `say` marks a point in the log |
| `map [R]` | top-down map of radius R (default 10), north up (see below) |
| `dig on\|off`, `pillar on\|off` | allow the route planner to dig through blocks / place blocks underneath to climb |
| `stop` | drop every command |

`map` legend, relative to your feet: `@` you, `.` same level, `+` one up (a
jump), `#` two or more up (wall), `-` one down, `v` two or three down, `O`
deeper (hole, cliff), `~` water, `^` lava, `?` not loaded.

## Routes and recovery

`Navigator` (nav.hpp) is A* for a 0.6 x 1.8 m body: walk (diagonals past clear
corners), jump one block up, drop up to 3 (any height into deep water), swim
up and down, dig through (same level, a staircase up, or down) and pillar up.
Lava is never entered or dug next to; unloaded chunks are solid. Deep water
(2+ blocks) can be floated on; a one-block puddle is waded through on its
floor, never floated over (that difference is what trapped the old walker at
lake edges). Searches are capped (20,000 nodes, 96 cells); a partial route
ends at the cell nearest the goal and is extended as the agent walks.

The agent (agent.hpp) follows the route with the same inputs a player uses,
turning at a capped rate. It replans every 4 s and whenever the world changes
under the route. **Stuck** = no progress toward the next waypoint for 1.25 s
(4x that while digging or pillaring). Recoveries, in turn: jump toward the
waypoint; swim up and push at the ledge (in water) or back off; replan with
digging allowed; strafe left/right with a jump; back off with a jump. Each one
is an event saying exactly where and why ("at 41.3 1.0 47.5 (cell 41 1 47),
wading, walls N0 E0 S1 W0, next step jump to 40 2 47"). After 8 recoveries
without getting closer to the goal the command fails with that description.
Out of air under water it swims up whatever it was doing.

## Playing

In the game window, player 1 driven by the agent:

```
dantes_cube --agent script.txt --agent-log run.jsonl
dantes_cube --agent - --agent-log -     # type commands on stdin, JSON on stdout
```

Headless, one batch at a time (loads and saves the world and player, so each
run continues the last):

```
dc_agent --world saves/agent --cmd "goto ~20 ~ ~0" --cmd "map 8"
dc_agent --world saves/agent --text --stdin      # readable output, interactive
```

Recorded with the HUD (offscreen Vulkan; lavapipe works):

```
dc_demo_capture --agent script.txt --hud --frames 3600 --every 6
```

Output is JSON lines: `{"type":"event","kind":"stuck",...}` for every event and
`{"type":"state",...}` (position, cell, chunk, facing, water, health, breath,
the blocks under/at the feet/head, the crosshair target, the agent's status)
once a second in the game, and at the end of each `dc_agent` batch.

## Regression trials

```
dc_agent --trials --seeds 1,2,3 [--only NAME] [--report trials.jsonl] [--text]
```

For each seed: a fresh world with trees and towns, then from spawn: walks
28 m in four directions and back, 64 m treks on the diagonals, swimming into
the nearest lake or sea and back to spawn, diving to the bottom and coming
back out, a steep bank (water next to a 2-block wall), digging into a 3-deep
hole and climbing out (with and without pillaring), and a trip into the
nearest cave. It prints every stuck event and exits 1 if a scenario fails.
ctest runs one cheap course (`trials.dc_agent.hole`, seed 3) plus `smoke.dc_agent` and `smoke.client.agent`.
