# Signs

Wooden signs with four lines of text, standing on the ground or hung on a
wall, written and rewritten by players and put up by towns.

![A standing and a wall sign](images/signs_scene.jpg)

## Blocks and items

`oak_sign`, `pine_sign`, `birch_sign` and `blackwood_sign` (game/content/sign_blocks.cpp),
drawn with that wood's planks. Each is a shaped family (`dc/world/shapes.hpp`)
of eight ids: four standing facings (`<wood>_sign`, `_east`, `_south`, `_west`,
shape `Sign`: a board on a post) and four wall facings (`<wood>_sign_wall`,
`_east_wall`, ..., shape `WallSign`: a board against the wall behind, like a
ladder). All variants have the standing `<wood>_sign` as their family, so
every sign breaks into that item. Signs are never solid: you walk through them.

Placement (`world::placementVariant`): clicking the side of a block hangs a
wall sign on it, text facing out; clicking a top (or bottom) face stands a
sign turned toward you. They are registered after every other block, so
saves keep their block ids, and add no texture layers.

Crafting (content.dcc): 6 planks + 1 stick -> 3 signs at a workbench. An axe
breaks them faster.

## Text

`dc/world/signs.hpp`: four lines of up to 15 characters, printable ASCII (what
the built-in font draws). The server sanitizes everything it is sent.

* **Server**: `Sim` keeps a `SignStore` for the whole world (it stays while a
  chunk is unloaded) and saves it as `signs.dcs` next to the region files
  (`world::encodeSigns`, versioned). A `PlayerCommand::sign` writes text if the
  voxel is a sign within reach; any edit that turns the voxel into something
  else (breaking, fluids) removes it.
* **Network** (protocol 6): a command carries sign text only when it has some.
  `ServerUpdate::signs` sends the text of every sign in each newly sent chunk,
  then changes in chunks the client already holds; empty lines mean "gone".
  `ClientWorld::signs()` drops text with its chunk and when an edit replaces the sign.
* **Drawing**: the client draws signs within 24 m of a view as world quads in
  the built-in font (`engine/client/src/sign_quads.cpp`), centred on the board
  (`world::signFace` says where).

## Editing

Placing a sign opens the editor at once; using it again (Place, not
crouching) reopens it with its text. Crouch + Place puts a block against it
instead. The editor (game/client/sign_ui.cpp) is per split-screen player:

| | Keyboard and mouse | Controller |
| --- | --- | --- |
| write | type | stick / d-pad to a key, A |
| delete | Backspace (on an empty line: back a line) | X |
| next line | Enter, Down (Enter on the last line is done) | Y, RB |
| previous line | Up | LB |
| done | Esc, or click Done | B or Start |

The mouse can click the on-screen keys too. Text is sent when the editor
closes, only if it changed.

![The editor, controller way](images/signs_editor.jpg)

## Towns

Every town gets a name (`game::townName`, from the seed; gloomier names for
blackwood hamlets) and a "Welcome to <name>" sign where each road leaves the
plaza, on a free verge spot, in the town's wood (oak, pine for alpine,
blackwood for hamlets). `TownInfo::name` and `signs` carry them; the sign
blocks are stamped with the town and their text comes through
`SimConfig::generatedSigns` (`game::townSignSource`) when the chunk is first
generated. Text a player wrote there wins. Signs are planned after the rest of
the layout, so existing towns keep every house where it was.

## Follow-ups

* Wall signs do not pop off when the block behind them is broken (ladders don't either).
* Standing signs have four facings, not sixteen.
* Text is flat-lit like other world quads (no voxel light yet).
