# Chat, commands and difficulty

Workstream Q1 of the parity plan. Headers: `dc/world/rules.hpp`,
`dc/sim/commands.hpp`, chat in `dc/net/protocol.hpp` (protocol v10),
`Client::sendChat` / `takeChat`. Code: `engine/sim/src/builtin_commands.cpp`,
`engine/sim/src/sim.cpp` (rules, chat queue), `game/client/chat_ui.*`.

## Chat in game

* **T** opens the chat line, **/** opens it with `/` typed. **Enter** sends,
  **Esc** closes, **Up / Down** bring back lines you sent.
* New lines show above the hotbar for 10 s and fade; the whole recent
  history shows while the line is open. Each split-screen player has their
  own box; typing needs a keyboard (pad players still read everything).
* Colours: chat white, `/me` lilac, whispers grey, server news yellow,
  command replies pale green, errors red.

## Commands

Anyone:

| Command | What it does |
| --- | --- |
| `/help [command]` | list commands, or show one's usage |
| `/list` | who is playing |
| `/msg <player> <text>` (`/tell`, `/w`) | whisper to one player |
| `/me <action>` | "* Dante waves" |
| `/seed` | the world seed |
| `/difficulty` | show the difficulty |
| `/gamerule [rule]` | list the rules or show one |

Cheats (the world has **Allow cheats** on, or the server console):

| Command | What it does |
| --- | --- |
| `/give [player] <item> [count]` | items (the player can be left out) |
| `/tp <x> <y> <z>`, `/tp <player>`, `/tp <player> <x> <y> <z>`, `/tp <player> <player>` | teleport; `~` and `~5` are relative to you |
| `/kill [player]` | dies (drops the inventory unless keepInventory) |
| `/clear [player] [item]` | empty an inventory |
| `/summon <creature> [x y z]` | spawn a creature (2 m in front of you by default) |
| `/difficulty <level>` | peaceful, easy, normal, hard (or p/e/n/h, 0-3) |
| `/gamerule <rule> <value>` | change a rule |
| `/say <text>` | announce to everyone |

Player arguments take a name (any case) or `@s` (you), `@p` (nearest),
`@a` (everyone), `@r` (random).

Modules add their own commands with `sim.commands().add({...}, handler)`
(the day/night thread adds `/time`). A handler answers with
`ctx.reply()` / `ctx.error()`; those go to the sender's chat.

## Difficulty

| | Peaceful | Easy | Normal | Hard |
| --- | --- | --- | --- | --- |
| Monsters | none (existing ones vanish) | spawn | spawn | spawn |
| Monster damage | - | base/2 + 1 (max base) | base | base x 1.5 |
| Hunger drain | none | yes | yes | yes |
| Starvation stops at | - | 10 health | 1 health | can kill |
| Health | refills 1 per 2 s | from food | from food | from food |

The sim applies them to hunger: Peaceful adds no exhaustion and refills the food bar, starvation stops at `starvationFloor`, and naturalRegeneration off stops food healing. Helpers in `dc/world/rules.hpp`
`hungerDrainScale`, `starvationFloor`) are what hunger (workstream D) and
night monsters (G) read.

## Game rules

`keepInventory` (false), `doMobSpawning`, `mobLoot`, `doTileDrops`,
`fallDamage`, `drowningDamage`, `fireDamage`, `naturalRegeneration`,
`doDaylightCycle`, `pvp` (false), `randomTickSpeed` (3; growth speed, 0 stops
growth). Without keepInventory, dying spills everything where you fell.

## Where it is stored

* New worlds take the Create World screen's **Difficulty** and **Allow
  cheats** (`world.dcw`), or the server's `--difficulty` / `--cheats`.
* After that the world's own `rules.dcr` (difficulty, cheats, every rule,
  plain text) wins; `/difficulty` and `/gamerule` change it.
* The dedicated server reads commands from stdin (the console may always
  cheat) and logs every public chat line.
