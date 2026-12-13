# Working in this repo

Read `docs/architecture.md` first: module map, owners and conventions.

- Build and test: `cmake --preset linux-debug && cmake --build --preset linux-debug && ctest --preset linux-debug`.
  Without vcpkg (Linux): apt install `libglm-dev libgtest-dev libbenchmark-dev libzstd-dev libvulkan-dev libvulkan-volk-dev
  libvulkan-memory-allocator-dev glslang-tools libstb-dev mesa-vulkan-drivers`, use preset `system-deps`
  (vk-bootstrap, enkiTS, Tracy, ImGui, FastNoise2, cgltf are fetched). `mesa-vulkan-drivers` (lavapipe) lets the renderer's GPU tests run without a GPU.
- Public headers (`engine/*/include/`) are frozen interfaces. Change them only in a separate, small PR
  that explains why; never as a side effect of implementation work.
- Stubs are marked `TODO(WSn)`. Replace the stub in the module your workstream owns; do not edit other
  workstreams' `src/` files.
- Every new behaviour gets a GoogleTest in `tests/`; every hot path gets a benchmark in `benchmarks/`.
- CI that blocks merges is only "Linux GCC (system packages)": build + tests. The Clang/Windows matrix,
  Vulkan validation, perf budgets and the benchmark gate run on demand (workflow_dispatch), weekly, or on a
  `milestone-*` tag. Don't spend effort chasing benchmark noise or flakes outside milestones.
- Warnings are errors in CI (MSVC /W4, Clang/GCC -Wall -Wextra -Wconversion -Wshadow).
- `sim` and `dantes_cube_server` must stay headless: no platform, render, client or tools dependencies.
