dc_add_module(worldgen
    SOURCES
        src/generator.cpp
    DEPS
        core
        world)
# WS5: FastNoise2 is not in vcpkg; add it with FetchContent (pinned tag) or a
# vcpkg overlay port under cmake/ports/fastnoise2, and link it PRIVATE here.
