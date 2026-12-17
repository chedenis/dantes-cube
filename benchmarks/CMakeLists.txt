find_package(benchmark CONFIG REQUIRED)

add_executable(dc_benchmarks
    core_bench.cpp
    world_bench.cpp
    meshing_bench.cpp
    input_bench.cpp
    net_bench.cpp
    worldgen_bench.cpp
    render_bench.cpp
    client_bench.cpp
    block_effects_bench.cpp
    fluid_bench.cpp
    circuits_bench.cpp
    creatures_bench.cpp
    avatar_bench.cpp
    light_bench.cpp
    items_bench.cpp
    towns_bench.cpp
    structures_bench.cpp
    discoveries_bench.cpp
    signs_bench.cpp
    audio_bench.cpp
    client_sounds_bench.cpp
    sound_names_bench.cpp
    map_bench.cpp
    recipe_book_bench.cpp
    sim_bench.cpp
    mesh_scheduler_bench.cpp
    ${PROJECT_SOURCE_DIR}/game/client/sound_events.cpp
    ${PROJECT_SOURCE_DIR}/game/client/explore_hud.cpp
    ${PROJECT_SOURCE_DIR}/game/client/inventory_ui.cpp ${PROJECT_SOURCE_DIR}/game/client/recipe_book.cpp)
target_include_directories(dc_benchmarks PRIVATE ${PROJECT_SOURCE_DIR}/tests ${PROJECT_SOURCE_DIR}/game/content
    ${PROJECT_SOURCE_DIR}/game/client)
target_link_libraries(dc_benchmarks PRIVATE
    dc::build_options dc::core dc::world dc::items dc::meshing dc::worldgen dc::net dc::creatures dc::sim dc::platform dc::assets dc::audio dc::render dc::client dc::game_towns dc::game_structures dc::game_content
    dc_camera_sandbox_lib
    benchmark::benchmark benchmark::benchmark_main)
# Input, renderer and fluid benchmarks use module internals (platform/src, render/src, sim/src).
target_include_directories(dc_benchmarks PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/platform/src ${PROJECT_SOURCE_DIR}/engine/render/src
    ${PROJECT_SOURCE_DIR}/engine/client/src ${PROJECT_SOURCE_DIR}/engine/sim/src)
target_compile_definitions(dc_benchmarks PRIVATE
    DC_CONTENT_FILE="${PROJECT_SOURCE_DIR}/game/assets/data/content.dcc"
    DC_AVATAR_GLB="${PROJECT_SOURCE_DIR}/game/assets/models/my_dude.glb")

if(DC_BUILD_TESTS)
    # Smoke run so benchmarks never rot. Budgets and regressions are enforced by the
    # bench-gate CI job (tools/bench_gate.py, benchmarks/budgets.json) on Release builds.
    add_test(NAME bench.smoke COMMAND dc_benchmarks --benchmark_min_time=0.01s)

    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME bench_gate.selftest
            COMMAND Python3::Interpreter ${PROJECT_SOURCE_DIR}/tests/bench_gate_test.py)
    endif()
endif()

# Per-chunk meshing time budget, enforced in CI on release builds (optimized
# code only; debug timings mean nothing).
add_executable(dc_meshing_budget meshing_budget.cpp)
target_include_directories(dc_meshing_budget PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(dc_meshing_budget PRIVATE dc::build_options dc::core dc::world dc::items dc::meshing)
if(DC_BUILD_TESTS AND CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$")
    add_test(NAME perf.meshing_budget COMMAND dc_meshing_budget)
    set_tests_properties(perf.meshing_budget PROPERTIES LABELS perf RUN_SERIAL TRUE)
    if(MSVC)
        # The budgets are Linux/Clang numbers (as in docs/performance-budgets.md).
        # MSVC code runs 1.6-2.5x slower here and hosted Windows runners swing
        # ~1.7x between runs, so Windows checks for gross regressions only.
        set_tests_properties(perf.meshing_budget PROPERTIES ENVIRONMENT DC_BUDGET_SCALE=3)
    endif()
endif()
