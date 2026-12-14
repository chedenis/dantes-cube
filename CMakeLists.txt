cmake_minimum_required(VERSION 3.25)

project(DantesCube
    VERSION 0.1.0
    DESCRIPTION "First-person voxel crafting game: dig down into hell"
    LANGUAGES C CXX) # C: imported vcpkg targets (GameNetworkingSockets) carry C compile features

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# ---- Options --------------------------------------------------------------
option(DC_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(DC_BUILD_TESTS        "Build unit tests (GoogleTest)" ON)
option(DC_BUILD_BENCHMARKS   "Build benchmarks (Google Benchmark)" ON)

# Optional backends. Each workstream turns its option ON (and the matching
# vcpkg manifest feature in CMakePresets.json) when its real code lands.
# With an option OFF the module compiles its stub/null backend instead.
option(DC_WITH_SDL      "platform: SDL3 window and input (vcpkg feature 'platform')" OFF)
option(DC_WITH_VULKAN   "renderer: Vulkan backend (vcpkg feature 'render')" ON)
option(DC_WITH_GNS      "net: GameNetworkingSockets transport (vcpkg feature 'net')" OFF)
option(DC_WITH_TRACY    "core: Tracy profiler zones (vcpkg feature 'profiling')" ON)
option(DC_WITH_IMGUI    "tools: Dear ImGui debug overlay (vcpkg feature 'debug-ui')" ON)

list(APPEND CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)
include(DcBuildOptions)
include(DcModule)

# ---- Third-party ----------------------------------------------------------
find_package(glm CONFIG REQUIRED)
include(DcThirdParty) # enkiTS, Tracy, ImGui (WS6)

# zstd for region files. vcpkg and newer upstream configs export zstd::libzstd;
# older distro configs (Ubuntu 24.04) only export the _static/_shared targets.
find_package(zstd CONFIG REQUIRED)
if(TARGET zstd::libzstd)
    set(DC_ZSTD_TARGET zstd::libzstd)
elseif(TARGET zstd::libzstd_static)
    set(DC_ZSTD_TARGET zstd::libzstd_static)
else()
    set(DC_ZSTD_TARGET zstd::libzstd_shared)
endif()

# ---- Engine modules (order follows the dependency graph) ------------------
# Before any add_subdirectory, so the smoke tests that game/ and tools/
# register (add_test) are part of ctest, not silently dropped.
if(DC_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(engine/core)
add_subdirectory(engine/platform)
add_subdirectory(engine/world)
add_subdirectory(engine/items)
add_subdirectory(engine/meshing)
add_subdirectory(engine/worldgen)
add_subdirectory(engine/net)
add_subdirectory(engine/creatures)
add_subdirectory(engine/sim)
add_subdirectory(engine/assets)
add_subdirectory(engine/audio)
add_subdirectory(engine/render)
add_subdirectory(engine/tools)
add_subdirectory(engine/client)

# ---- Executables -----------------------------------------------------------
add_subdirectory(game)
add_subdirectory(tools)

if(DC_BUILD_TESTS)
    add_subdirectory(tests)
endif()

if(DC_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()
