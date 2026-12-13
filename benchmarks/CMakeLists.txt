find_package(benchmark CONFIG REQUIRED)

add_executable(dc_benchmarks
    core_bench.cpp
    world_bench.cpp
    meshing_bench.cpp
    worldgen_bench.cpp
    towns_bench.cpp)
target_link_libraries(dc_benchmarks PRIVATE
    dc::build_options dc::core dc::world dc::meshing dc::worldgen dc::game_towns
    benchmark::benchmark benchmark::benchmark_main)

if(DC_BUILD_TESTS)
    # Smoke run so benchmarks never rot. Budget enforcement (docs/performance-budgets.md)
    # is added by WS6 as a separate CI step on release builds.
    add_test(NAME bench.smoke COMMAND dc_benchmarks --benchmark_min_time=0.01s)
endif()
