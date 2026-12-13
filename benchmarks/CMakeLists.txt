find_package(benchmark CONFIG REQUIRED)

add_executable(dc_benchmarks
    core_bench.cpp
    world_bench.cpp
    meshing_bench.cpp)
target_include_directories(dc_benchmarks PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(dc_benchmarks PRIVATE
    dc::build_options dc::core dc::world dc::meshing dc::worldgen
    benchmark::benchmark benchmark::benchmark_main)

if(DC_BUILD_TESTS)
    # Smoke run so benchmarks never rot. Budget enforcement (docs/performance-budgets.md)
    # is added by WS6 as a separate CI step on release builds.
    add_test(NAME bench.smoke COMMAND dc_benchmarks --benchmark_min_time=0.01s)
endif()

# Per-chunk meshing time budget, enforced in CI on release builds (optimized
# code only; debug timings mean nothing).
add_executable(dc_meshing_budget meshing_budget.cpp)
target_include_directories(dc_meshing_budget PRIVATE ${PROJECT_SOURCE_DIR}/tests)
target_link_libraries(dc_meshing_budget PRIVATE dc::build_options dc::core dc::world dc::meshing)
if(DC_BUILD_TESTS AND CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo)$")
    add_test(NAME perf.meshing_budget COMMAND dc_meshing_budget)
    set_tests_properties(perf.meshing_budget PROPERTIES LABELS perf RUN_SERIAL TRUE)
endif()
