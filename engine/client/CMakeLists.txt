# Local players: camera, prediction, split screen, place/break tool, meshing schedule.
# Depends on everything except sim (the server is reached only through net).
dc_add_module(client
    SOURCES
        src/camera.cpp
        src/avatar.cpp
        src/figures.cpp
        src/client.cpp
        src/climate_tint.cpp
        src/entity_view.cpp
        src/block_effects.cpp
        src/combat_view.cpp
        src/item_quads.cpp
        src/held_item.cpp
        src/armor_view.cpp
        src/mesh_scheduler.cpp
    DEPS
        core
        platform
        world
        items
        meshing
        net
        worldgen
        creatures
        assets
        render
        tools)
