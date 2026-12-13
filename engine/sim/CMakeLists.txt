# The authoritative game. No window, GPU or input code may ever be linked here,
# so the same library runs a headless dedicated server.
dc_add_module(sim
    SOURCES
        src/sim.cpp
        src/fluid_sim.cpp
        src/server.cpp
    DEPS
        core
        world
        worldgen
        net)
# WS8: link EnTT here (vcpkg feature 'sim') when entities move to an ECS.
