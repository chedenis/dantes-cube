# The authoritative game. No window, GPU or input code may ever be linked here,
# so the same library runs a headless dedicated server.
dc_add_module(sim
    SOURCES
        src/sim.cpp
        src/circuit_sim.cpp
        src/fluid_sim.cpp
        src/chunk_loader.cpp
        src/chests.cpp
        src/structure_sim.cpp
        src/boss_sim.cpp
        src/combat.cpp
        src/husbandry.cpp
        src/alchemy.cpp
        src/server.cpp
        src/commands.cpp
        src/progress_tracker.cpp
        src/progress_commands.cpp
        src/builtin_commands.cpp
    DEPS
        core
        world
        items
        worldgen
        net
        creatures)
