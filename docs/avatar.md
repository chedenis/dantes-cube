# Player avatar

Every player is drawn with the textured glTF model in
`game/assets/models/my_dude.glb` (Ches's character: a cute, blocky,
blue-bearded dwarf in an orange coat, made in Tripo). Other players see it in
split screen and online; you see your own in third person.

## The model

| | |
| --- | --- |
| Source | Tripo export, glTF 2.0 binary (GLB), 1.2 MB |
| Mesh | 1 mesh, 1 primitive: 10,660 vertices, 10,478 triangles, positions/normals/UVs |
| Material | 1 PBR material, base colour only (2048x2048 JPEG), metallic 0, roughness 0.9, double-sided |
| Rig | none (no skin, no animations) |
| Size | 1.0 unit tall, 0.64 wide, 0.45 deep, feet at y = 0, faces +Z |

At load the client turns it 180 degrees (players face -Z, see
`docs/architecture.md`) and scales it to 1.8 m, the player's collision height.

## Pipeline

1. `dc::assets::loadGltf` (new module `engine/assets`, cgltf) bakes every
   triangle primitive into one model-space mesh and keeps the base-colour image
   as encoded bytes. `fitToHeight` puts the feet at the origin.
2. `Renderer::addModel` uploads vertices (storage buffer, pulled in
   `model.vert`), indices and the texture (decoded with stb_image, mipmapped).
3. Every frame the client poses one `render::ModelInstance` per player and
   calls `Renderer::setModelInstances`. One indexed, instanced draw per model
   per view, after the entity boxes, with the same shading and fog.

## Animation

The model has no skeleton, so the motion is procedural
(`engine/client/src/avatar.cpp`):

* walking: the body waddles side to side onto the stepping foot and bobs at
  mid-stride; the feet (the bottom 6.8% of the model) step forward and lift in
  the vertex shader, left and right in opposite phase;
* sprinting leans forward, crouching leans and lowers, jumping stops the steps;
* standing still sways gently; taking damage flashes red like the creatures.

Walk phase advances 7 radians per metre, the same cadence as the creatures.
If a rigged version of the model arrives later, skinning can replace the foot
band without changing the public interfaces.

## Cameras and visibility

* F5 (keyboard) or right stick click (gamepad) toggles third person per
  player. The camera sits 3.5 m behind the eye along the look direction and is
  pulled in where a block is in the way. Aiming still uses the eye ray.
* `ModelInstance::hiddenInViews` hides a player's own body in their own
  first-person view, and any avatar whose body contains a view's camera (two
  players standing on the same spot, e.g. at spawn).
* Without a model file (or with a null renderer) players fall back to the box
  model from `creatures::playerModel()`.

Options: `ClientConfig::avatarModel`, `avatarHeight`, `avatarYawDegrees`,
`startInThirdPerson`, `thirdPersonDistance`. Command line:
`dantes_cube --avatar FILE.glb --third-person`, `dc_demo_capture --third-person`.

## Tools and tests

* `avatar_gallery [--model FILE.glb] [--frames N]` renders a turnaround, a
  close-up and a walk cycle offscreen.
* Tests: `tests/gltf_test.cpp`, `tests/avatar_test.cpp`, model cases in
  `tests/render_vk_test.cpp` and `tests/client_game_test.cpp`.
* Benchmarks: `BM_PoseAvatars64`, `BM_LoadAvatarGlb` (`benchmarks/avatar_bench.cpp`).

To swap in another character, drop a `.glb` into `game/assets/models/` and
pass `--avatar`, or change the default path in `game/client/main.cpp`.
