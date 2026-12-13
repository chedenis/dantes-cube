# Dante's Cube

A first-person voxel crafting game: Diablo 1 meets Minecraft. Dig down, through
stone and deep caves, into hell.

Custom C++20 engine on Vulkan 1.3, built for Windows, Linux and Steam Deck,
with local split screen (1 to 4 players) and online multiplayer from day one.

## Build

Requirements: CMake 3.25+, Ninja, a C++20 compiler (MSVC 2022, Clang 17+ or GCC 13+),
and [vcpkg](https://github.com/microsoft/vcpkg) with `VCPKG_ROOT` set.

```sh
cmake --preset linux-debug        # or linux-release, windows-debug, windows-release
cmake --build --preset linux-debug
ctest --preset linux-debug
./build/linux-debug/bin/dantes_cube --players 2
./build/linux-debug/bin/dantes_cube_server --ticks 300
```

## Play (Milestone 1)

```sh
./build/linux-debug/bin/dantes_cube                  # single player; the world saves to saves/world
./build/linux-debug/bin/dantes_cube --players 4      # split screen; each new gamepad joins a free slot
./build/linux-debug/bin/dantes_cube --host           # host an online game on port 27020
./build/linux-debug/bin/dantes_cube --connect 192.168.1.20:27020
```

Mouse to look, WASD to move, Space jump, Ctrl crouch, Shift sprint, left click
breaks the block under the crosshair, right click places the selected block,
the mouse wheel (or the shoulder buttons) picks the block, Esc frees the mouse.
The world autosaves every minute and on exit; `--world DIR` picks another save,
`--seed N` seeds a new one, `--no-save` plays without one. See
[docs/client.md](docs/client.md) for how a frame works.

Recording the demo needs no window: `dc_demo_capture --players 4 --out frames`
runs the game with scripted input and writes PNG frames.

The HUD in the top-left corner shows your coordinates (north is -Z, east +X),
block, chunk, compass facing and what you stand on; F3 cycles it. An agent can
play for you from text commands (`goto X Y Z`, `dig`, `map`, ...), with route
planning and stuck recovery: `dantes_cube --agent script.txt`, headless
`dc_agent --cmd "goto ~20 ~ ~0"`, and regression trials `dc_agent --trials`.
See [docs/agent.md](docs/agent.md).

Online play needs the GameNetworkingSockets transport (`DC_WITH_GNS`, on in the
vcpkg presets). Run `dantes_cube_server --port 27020` on the host; see
[docs/networking.md](docs/networking.md).

On Windows run the presets from a "x64 Native Tools" prompt (or open the folder
in Visual Studio / CLion, which read `CMakePresets.json` directly).

No vcpkg? On Linux, `sudo apt install libglm-dev libgtest-dev libbenchmark-dev libzstd-dev libvulkan-dev
libvulkan-volk-dev libvulkan-memory-allocator-dev glslang-tools libstb-dev mesa-vulkan-drivers`
and use the `system-deps` preset; enkiTS, Tracy, ImGui and cgltf are then fetched from
git at the versions vcpkg pins (`cmake/DcThirdParty.cmake`).

Profiling: every build has the Tracy client (on demand, so it costs nothing until
a profiler connects). Run the game, open the Tracy 0.15 profiler and connect to
`localhost`. `dantes_cube --overlay --stress-jobs` shows the ImGui debug overlay
and a parallel workload on every core.

Renderer demo (no window needed; draws the 10,000-chunk test world offscreen):

```sh
./build/linux-debug/bin/dc_render_demo --views 4 --out split.png   # see docs/renderer.md for options
```

## Layout

| Path | What |
| --- | --- |
| `engine/<module>/include/dc/<module>/` | Public headers: the only way modules talk to each other |
| `engine/<module>/src/` | Private implementation |
| `game/client`, `game/server` | The game executable and the headless dedicated server |
| `game/content` | Game blocks and (later) items, quests, maps |
| `tools/` | Standalone developer tools (world-gen viewer, ...) |
| `tests/` | GoogleTest unit tests, plus a check that every public header compiles alone |
| `benchmarks/` | Google Benchmark, with budgets in `docs/performance-budgets.md` |
| `docs/` | Architecture, budgets, workstream ownership |

See [docs/architecture.md](docs/architecture.md) for the module map and rules.
