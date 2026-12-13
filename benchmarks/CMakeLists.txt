find_package(benchmark CONFIG REQUIRED)

add_executable(dc_benchmarks
    core_bench.cpp
    world_bench.cpp
    meshing_bench.cpp
    input_bench.cpp)
target_link_libraries(dc_benchmarks PRIVATE
    dc::build_options dc::core dc::world dc::meshing dc::worldgen dc::platform dc_camera_sandbox_lib
    benchmark::benchmark benchmark::benchmark_main)
target_include_directories(dc_benchmarks PRIVATE ${PROJECT_SOURCE_DIR}/engine/platform/src)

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
