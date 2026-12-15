# Architecture

Engine plan: Milestone 1 (approved 2026-12-13). This document is the in-repo
summary that code reviews check against.

## Modules

Each module is a static library `dc::<name>` with public headers under
`engine/<name>/include/dc/<name>/`. Dependencies only point down this table.

| Module | Owns | Depends on | Workstream |
| --- | --- | --- | --- |
| core | types, log, assert, time, FrameArena/Pool, JobSystem, file IO, hashes, profiler macros | glm | WS0, then WS6 (jobs, Tracy) |
| platform | Window, per-player InputSnapshot, gamepad assignment | core | WS4 |
| world | BlockRegistry, ChunkData, World, raycast, player movement/collision, region saves, voxel light | core | WS2 (movement: WS8, light: WS1) |
| items | ItemRegistry, Inventory, data-driven content (items, drops, recipes) | core, world | Crafting |
| meshing | PackedVertex, MeshData, `meshChunk()` (pure) | core, world | WS3 |
| worldgen | `Generator::generate()` (pure, deterministic), strata | core, world | WS5 |
| net | protocol messages, Transport (loopback, GNS), Replicator, ClientWorld | core, world | WS8 |
| creatures | creature/NPC catalog, utility AI, voxel A*, steering, spawning, box models, client interpolation (EnTT) | core, world, worldgen, net | creatures thread |
| sim | authoritative Sim (30 Hz) and Server, chat commands and game rules (see [commands.md](commands.md)), statistics, advancements and game modes ([advancements.md](advancements.md)); headless | core, world, items, worldgen, net, creatures | WS8 |
| render | Renderer (Vulkan), View, split-screen layouts | core, platform, world, meshing | WS1 |
| tools | debug panel registry, ImGui overlay, frame stats | core, platform | WS6 |
| assets | glTF/GLB model loading (cgltf) into flat CPU meshes | core | avatar thread |
| audio | background music: zone table, crossfading MusicDirector, miniaudio playback (see [audio.md](audio.md)) | core | audio thread |
| client | Client frame loop, FirstPersonCamera, prediction, player avatars, townsfolk figures and third-person camera | everything except sim | WS4 (camera) / WS7 |

Two deliberate differences from the plan doc, both to keep the graph acyclic:

* `sim` depends on `net` for the shared message types (`PlayerCommand`,
  `EntityState`, ...). `net` never depends on `sim`; the `Replicator` takes
  plain data (`ReplicationInput`).
* Player movement (`world/physics.hpp`) lives in `world` so the server and
  client prediction run the same code without the client linking `sim`.
* Replication is per connection, not per player, since one client can host up
  to four split-screen players that share one world copy.

## Frozen headers

Public headers are frozen: every workstream codes against them, using the
WS0 stubs or its own mocks. A change to any file under `engine/*/include/`
goes in a small PR of its own, reviewed by the WS0 owner, before the code that
needs it. Stub bodies are marked `TODO(WSn)` with the owning workstream.

## Conventions

* Right-handed, +Y up, 1 unit = 1 metre = 1 voxel. Yaw 0 looks down -Z.
* Chunks are cubic 32^3 (`dc::world::kChunkSize`); the world is unbounded in Y.
* Local voxel index = `x + z*32 + y*1024`.
* Face order: +X, -X, +Y, -Y, +Z, -Z (`dc::world::Face`).
* Block shapes (`dc/world/shapes.hpp`): non-cube blocks (slabs, stairs, ladders,
  fences, cross plants) are never opaque and are built from boxes on a 1/8 m
  grid. Orientation is part of the block id: each facing / half is its own
  BlockId in one family (`oak_stairs`, `oak_stairs_east`, `oak_stairs_top`, ...),
  and `BlockInfo::family` names the block players hold and get back.
* Namespaces: `dc::<module>`; files `snake_case.hpp`; types `PascalCase`;
  functions `camelCase`; members `m_name`.
* No heap allocation per frame on hot paths (FrameArena), chunk data holds no
  pointers, and every hot path gets a benchmark.
* Jobs: one `JobSystem` per process, created on the main thread. Only that
  thread and its workers may submit or wait. Put `DC_PROFILE_ZONE()` at the top
  of anything that runs as a job so it shows up per worker in Tracy.
* Debug UI: register a panel by name with `dc::tools::registerPanel`; wrap the
  ImGui calls in `#if DC_WITH_IMGUI`. Built-in panels: Frame stats, Network, Profiler.
* The `sim` and `game/server` targets must never link platform, render, audio or client.

## Optional backends

Real backends are behind CMake options so CI stays fast until they exist:
`DC_WITH_SDL` (WS4), `DC_WITH_VULKAN` (WS1, on by default; see [renderer.md](renderer.md)), `DC_WITH_GNS` (WS8),
`DC_WITH_TRACY` and `DC_WITH_IMGUI` (WS6, both ON by default). The job system
always uses enkiTS (vcpkg feature `runtime`). When a workstream turns its option
on by default, it also adds the matching vcpkg feature (`platform`, `render`,
`net`, `runtime`, `profiling`, `debug-ui`) to `VCPKG_MANIFEST_FEATURES`
in the `vcpkg` preset. FastNoise2 is not in vcpkg; WS5 adds it with
FetchContent or an overlay port. EnTT is a base vcpkg dependency (used by
`creatures`); `system-deps` fetches it.
