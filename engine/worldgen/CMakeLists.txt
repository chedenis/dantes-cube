# FastNoise2 is not in vcpkg, so it is fetched at a pinned release. Strict FP
# makes every SIMD level (SSE2 ... AVX-512, NEON) produce bit-identical noise,
# which generate()'s determinism contract needs (server and clients agree).
include(FetchContent)
set(FASTNOISE2_NOISETOOL OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_TOOLS OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_TESTS OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_UTILITY OFF CACHE BOOL "" FORCE)
set(FASTNOISE2_STRICT_FP ON CACHE BOOL "" FORCE)
FetchContent_Declare(FastNoise2
    GIT_REPOSITORY https://github.com/Auburn/FastNoise2.git
    GIT_TAG        v1.1.1
    GIT_SHALLOW    TRUE
    SYSTEM
    EXCLUDE_FROM_ALL)
set(_dc_saved_shared ${BUILD_SHARED_LIBS})
set(BUILD_SHARED_LIBS OFF)
FetchContent_MakeAvailable(FastNoise2)
set(BUILD_SHARED_LIBS ${_dc_saved_shared})
foreach(t FastNoise FastSIMD FastSIMD_FastNoise)
    if(TARGET ${t})
        set_target_properties(${t} PROPERTIES FOLDER "third_party")
    endif()
endforeach()

dc_add_module(worldgen
    SOURCES
        src/biome.cpp
        src/blocks.cpp
        src/generator.cpp
        src/noise.cpp
        src/ores.cpp
        src/water.cpp
    DEPS
        core
        world
    PRIVATE_LIBS
        FastNoise2)

# Our own float maths must not be fused into FMAs differently per compiler/CPU.
if(NOT MSVC)
    target_compile_options(dc_worldgen PRIVATE -ffp-contract=off)
else()
    target_compile_options(dc_worldgen PRIVATE /fp:precise)
endif()
