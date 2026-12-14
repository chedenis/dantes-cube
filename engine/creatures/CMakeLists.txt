# Creatures: archetype catalog and box models (shared by server and client),
# the server's creature system (EnTT, utility AI, pathfinding, spawning) and
# client-side interpolation. Headless: no platform, render or client deps.
dc_add_module(creatures
    SOURCES
        src/bodies.cpp
        src/brain.cpp
        src/catalog.cpp
        src/interpolation.cpp
        src/locomotion.cpp
        src/medium.cpp
        src/model.cpp
        src/pathfinding.cpp
        src/roster.cpp
        src/spawning.cpp
        src/steering.cpp
        src/system.cpp
    DEPS
        core
        world
        worldgen
        net
    PRIVATE_LIBS
        EnTT::EnTT)
