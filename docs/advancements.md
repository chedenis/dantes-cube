# Advancements, statistics and game modes

Workstream Q2. Headers: `dc/items/progress.hpp` (PlayerStats, AdvancementBook, saved progress),
`dc/world/rules.hpp` (GameMode), `dc/net/protocol.hpp` (ProgressSnapshot, EntityState::mode).
Sim side: `engine/sim/src/progress_tracker.*` and `progress_commands.cpp`. Client screen:
`game/client/progress_ui.*` (key **L**).

## Statistics

Per player, saved with game modes and advancements in `<world>/progress.dcp`. Keys are
`kind.thing` counters:

| key | bumped when |
| --- | --- |
| `mined.<block>`, `placed.<block>` | a block is broken / placed |
| `crafted.<item>`, `obtained.<item>` | crafted; carried count rises (any source) |
| `eaten.<item>` | finished eating |
| `killed.<creature>`, `mob_kills`, `player_kills`, `damage_dealt` | combat |
| `damage_taken`, `deaths`, `killed_by.<cause>` | hurt / died |
| `walk_cm`, `sprint_cm`, `swim_cm`, `climb_cm`, `fly_cm`, `fall_cm`, `jumps` | movement |
| `play_time`, `time_since_death` (ticks), `max_depth` (blocks below sea level) | every tick |
| `visited.<biome>` | standing in a surface biome |
| `sleep`, `trades`, `bred`, `tamed`, `enchanted`, `brewed` | other workstreams call `Sim::addStat` |

## Advancements

`game/assets/data/advancements.dca`, sections `[advancement name]` with `title`, `text`,
`parent` (earlier section), `icon`, `frame` (task/goal/challenge), `hidden`, and one or more
`need = <stat>[|<stat>...] [amount]` lines (`prefix*` sums a family). Every need must be met.
Names are append-only (saves hold them). `announceAdvancements` game rule controls the chat line.

## Game modes

- **Survival**: normal.
- **Creative**: no damage, hunger or drowning; instant breaking without drops or tool wear;
  placing keeps the stack; double-tap jump to fly; pick-block conjures a full stack.
  Monsters ignore you.
- **Spectator**: flies through blocks, invisible to others, cannot touch the world.
- **Hardcore** (world flag, Create World or server `--hardcore`): difficulty locked to Hard;
  dying turns the player into a spectator for good. Hearts are drawn in the hardcore style.

## Commands

- `/gamemode <survival|creative|spectator> [player]` (alias `gm`, cheat)
- `/advancement` lists yours; `/advancement grant|revoke <player> <name|everything>` (cheat)
- `/stats [player] [prefix]`
