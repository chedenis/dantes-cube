# Townsfolk and chickens

![Townsfolk lineup](images/townsfolk-lineup.jpg)

The player dwarf's neighbours: fifteen townsfolk and a chicken, voxel models in
the style of Ches's concept sheets, drawn with the same glTF model path as the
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
| 10 | tinker.glb | Tibbs | tinker (brass goggles) | rocks |
| 11 | herbalist.glb | Fennel | herbalist | sway |
| 12 | hunter.glb | Ayo | hunter | stands still |
| 13 | apothecary.glb | Juniper | apothecary | sway |
| 14 | mayor.glb | Mayor Aldous | mayor | slow nods |
| - | chicken.glb | Chicken | animal | pecks the ground |
| - | deer.glb | Deer (`fawn` archetype) | animal | small slow grazing dips |
| - | rabbit.glb | Rabbit | animal | small slow grazing dips |

## Deer

![The deer in game](images/deer.jpg)

The `fawn` archetype is drawn with Ches's Tripo3D deer, not a voxgen model.
`tools/blender/fix_deer.py` (headless Blender or the `bpy` wheel) turns the raw
export `tools/blender/deer_tripo.glb` into `townsfolk/deer.glb`: it deletes the
modelled eyes (the eyes live only in the texture, repainted cleanly by
`paint_deer_eyes.py`), squares the body, turns the head upright and centres it
over the body, faces -Z with feet at the origin and scales it to 1.25 m (antler
tips; the archetype's collision height is 1.2 m). The legs are left straight
and symmetric because the model shader steps the bottom `footHeight` (0.22 m)
of the model. Its idle is `FigureIdle::Graze`: a four-legged body tips about
its feet, so grazing is a small slow dip instead of the chicken's deep peck.

## Skin and hair

![The same townsfolk as different people](images/townsfolk-variations.jpg)

Every villager gets its own skin tone and hair colour, so the fifteen models
make a varied town. The generator marks skin texels (face, hands) and hair
texels (hair, beards, moustaches, the guard's crown, the weaver's bun) in the
texture's alpha: `render::kModelSkinAlpha` (64..127) and `kModelHairAlpha`
(128..191), with the low six bits holding the texel's brightness relative to
the material's base colour, so shading and jitter survive recolouring. Colour
channels keep the modelled colour, so other glTF viewers (which ignore alpha
in opaque materials) and `recolor = 0` show the townsfolk as designed.

`ModelInstance::recolor` carries the colours (skin RGB565 low, hair high).
`figureRecolor(spec, entityId)` picks them from nine natural skin tones and
eleven hair colours (black, browns, auburn, red, blondes, grey, white); elders
(lamplighter, gardener, trapper, mayor) only get grey, silver or white hair.
It is keyed on the entity id, so every client sees the same person and it
never flickers. The player's dwarf is not recoloured: its Tripo texture has no
skin and hair marks and its blue hair is the character.

## How it fits together

* **Models.** `tools/voxgen/townsfolk.py` (Python, stdlib only) builds each
  character from boxes on a 0.1 m voxel grid (the chicken on 0.032 m), meshes
  the exposed faces, bakes a 256 px texture with a little per-voxel shade
  jitter (nearest filtering) and writes `game/assets/models/townsfolk/*.glb`
  with feet at the origin, facing -Z, in metres. The output is deterministic;
  re-run the script after editing a character.
* **Roster.** Villager variant *i* (`EntityState::variant`, the palette index)
  is townsfolk *i*: the fifteen villager palettes in
  `engine/creatures/src/roster.cpp` match the models' colours, so the box model
  fallback still looks like the right person. `chicken` is appended to the
  roster (wire ids are append-only): a skittish grass walker that also spawns
  in the wild.
* **Towns.** `populateSettlements` gives a settlement's villagers consecutive
  variants from a random start, so a town of up to fifteen has no two
  villagers in the same outfit, and puts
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

* `dc_demo_capture --towns --third-person` records the home town with its
  villagers and chickens, as the game generates it.

* `avatar_gallery` also writes `lineup.png`, `new_townsfolk.png` and
  `variations.png` when the townsfolk models are next to it.
* Tests: `tests/figures_test.cpp` (table matches the roster, every GLB loads
  standing on its feet at a sane height, poses, stable and varied skin/hair),
  `VulkanRenderer.RecoloursSkinAndHairTexelsPerInstance`, `ClientGame.Townsfolk*` and
  `CreaturesStayBoxesWithoutFigureModels` in `tests/client_game_test.cpp`,
  `CreatureSystem.VillagersLiveInTheirSettlement` (distinct variants, plaza
  chickens).
* Benchmark: `BM_PoseFigures64` (`benchmarks/avatar_bench.cpp`).

## Follow-ups

* Roles are looks and idles only; jobs (the lamplighter lighting lanterns at
  dusk, the smith at an anvil) need day/night and work POIs first.

## Rabbit

![Rabbits beside a deer](images/rabbits.jpg)

The `rabbit` archetype is drawn with Ches's Tripo3D rabbit.
`tools/blender/fix_rabbit.py` turns `tools/blender/rabbit_tripo.glb` into
`townsfolk/rabbit.glb`. Tripo built the eyes as sunken sockets (eyeballs,
lids, a muzzle of many small pieces) that wrap round the head's corners, so
the script renders the head's front and both sides unlit and straight on,
keeps Tripo's eyes as they looked (Ches likes them; `paint_rabbit_eyes.py`
only trims the render and whitens the grey left highlight), deletes
every piece of those three sides and puts one flat textured quad on each. The
old atlas shrinks to 3/4 of the texture and the three new faces sit along
the bottom. It is 0.45 m to the ear tips; the rabbit's hitbox is 0.3 m tall
and 0.28 m wide to match (its box fallback model is scaled down too).
