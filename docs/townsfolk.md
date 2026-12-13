# Townsfolk and chickens

![Townsfolk lineup](images/townsfolk-lineup.jpg)

The player dwarf's neighbours: ten townsfolk and a chicken, voxel models in the
style of Ches's concept sheet, drawn with the same glTF model path as the
player avatar (see [avatar.md](avatar.md)).

| variant | file | name | role | idle |
|---|---|---|---|---|
| 0 | friar.glb | Brother Alder | friar | slow nods |
| 1 | flower_seller.glb | Marigold | merchant (planter cart) | rocks heel to toe |
| 2 | courier.glb | Wren | courier | rocks, eager to go |
| 3 | guard.glb | Rowan | guard | stands still |
| 4 | lamplighter.glb | Old Tobin | lamplighter (pole) | sway |
| 5 | gardener.glb | Pip Bramble | gardener | sway |
| 6 | weaver.glb | Elsie | weaver | sway |
| 7 | miner.glb | Brom Ironside | miner | sway |
| 8 | smith.glb | Garrick | smith | stands still |
| 9 | trapper.glb | Old Hesk | trapper | slow nods |
| - | chicken.glb | Chicken | animal | pecks the ground |

## How it fits together

* **Models.** `tools/voxgen/townsfolk.py` (Python, stdlib only) builds each
  character from boxes on a 0.1 m voxel grid (the chicken on 0.032 m), meshes
  the exposed faces, bakes a 256 px texture with a little per-voxel shade
  jitter (nearest filtering) and writes `game/assets/models/townsfolk/*.glb`
  with feet at the origin, facing -Z, in metres. The output is deterministic;
  re-run the script after editing a character.
* **Roster.** Villager variant *i* (`EntityState::variant`, the palette index)
  is townsfolk *i*: the ten villager palettes in
  `engine/creatures/src/roster.cpp` match the models' colours, so the box model
  fallback still looks like the right person. `chicken` is appended to the
  roster (wire ids are append-only): a skittish grass walker that also spawns
  in the wild.
* **Towns.** `populateSettlements` gives a settlement's villagers consecutive
  variants from a random start, so a town of up to ten has no twins, and puts
  three chickens (`kChickensPerSettlement`) on the plaza.
* **Client.** `ClientConfig::figureModels` names the folder
  (`bin/assets/models/townsfolk`, copied there by `game/assets`). `FigureModels`
  (`engine/client/src/figures.*`) loads each file at its native size; the table
  in `figures.cpp` maps archetype and variant to file, name, role, foot band
  and idle. `EntityView` draws an entity with a model as one `ModelInstance`
  instead of boxes; everything else (and everything, if a file is missing)
  stays boxes.
* **Animation** (`poseFigure`), all code-driven like the dwarf: waddle, bob and
  stepping feet while walking (chickens step three times as fast); a forward
  lean when running; nodding and a little shoulder turn while talking; pecking
  for `Graze` and for the chicken's idle; a crouch for `Hide`; a lunge for
  `Attack`; a wobble and red flash when hurt; keeling over onto the side when
  dead. The merchant's foot band is only her shoes, so the cart stays put.

## Tools and tests

* `avatar_gallery` also writes `lineup.png` and two close-ups when the
  townsfolk models are next to it.
* Tests: `tests/figures_test.cpp` (table matches the roster, every GLB loads
  standing on its feet at a sane height, poses), `ClientGame.Townsfolk*` and
  `CreaturesStayBoxesWithoutFigureModels` in `tests/client_game_test.cpp`,
  `CreatureSystem.VillagersLiveInTheirSettlement` (distinct variants, plaza
  chickens).
* Benchmark: `BM_PoseFigures64` (`benchmarks/avatar_bench.cpp`).

## Follow-ups

* The towns `SettlementSource` adapter (towns' `TownPass::townsNear` to
  `creatures::SettlementSource`) is written by whichever of the towns PR and
  the creatures PR lands on main second; until then towns have no villagers in
  the game, only in tests.
* Roles are looks and idles only; jobs (the lamplighter lighting lanterns at
  dusk, the smith at an anvil) need day/night and work POIs first.
