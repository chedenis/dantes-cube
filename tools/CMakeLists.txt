# Standalone developer tools (executables). The engine-side debug UI lives in engine/tools.
# WS5 adds the world-gen cross-section viewer here (e.g. tools/worldgen_slice/).
add_subdirectory(camera_sandbox)

# World-gen cross-section viewer (headless, writes a PNG).
dc_add_executable(worldgen_slice
    SOURCES worldgen_slice/main.cpp
    DEPS core world worldgen)
set_target_properties(worldgen_slice PROPERTIES FOLDER "tools")
if(DC_BUILD_TESTS)
    add_test(NAME smoke.worldgen_slice
        COMMAND worldgen_slice --width 64 --depth 200 --out ${CMAKE_CURRENT_BINARY_DIR}/smoke_slice.png)
endif()

# Renderer demo: draws the 10,000-chunk test world offscreen and writes a PNG.
# It uses renderer internals (offscreen target, test scene), so it sees render/src.
dc_add_executable(dc_render_demo
    SOURCES render_demo/main.cpp
    DEPS core world meshing render)
target_include_directories(dc_render_demo PRIVATE ${PROJECT_SOURCE_DIR}/engine/render/src)

# Milestone 1 demo recorder: the whole game (server, client, autopilot) with the
# renderer drawing offscreen, writing PNG frames. Uses renderer internals.
dc_add_executable(dc_demo_capture
    SOURCES demo_capture/main.cpp ${PROJECT_SOURCE_DIR}/game/client/autopilot.cpp ${PROJECT_SOURCE_DIR}/game/client/agent_input.cpp
    DEPS core platform world meshing worldgen net sim render client game_towns game_structures game_content game_agent)
target_include_directories(dc_demo_capture PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/game/client ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(dc_demo_capture block_textures models)
# --scene depths loads the block PNGs straight from the source tree.
target_compile_definitions(dc_render_demo PRIVATE
    DC_SOURCE_BLOCK_TEXTURES="${PROJECT_SOURCE_DIR}/game/assets/textures/blocks")

# Fluids viewer: generated oceans, reefs, lakes and lava rendered offscreen,
# optionally after pouring fluid and running the server's flow sim.
dc_add_executable(dc_fluid_shot
    SOURCES fluid_shot/main.cpp
    DEPS core world meshing worldgen net sim render game_content)
target_include_directories(dc_fluid_shot PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/engine/sim/src ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(dc_fluid_shot block_textures)
set_target_properties(dc_fluid_shot PROPERTIES FOLDER "tools")

# Circuit viewer: circuit scenes on a grass stage, run through the server's
# CircuitSim and rendered offscreen to PNG sequences.
dc_add_executable(dc_circuit_shot
    SOURCES circuit_shot/main.cpp
    DEPS core world meshing net sim render game_content)
target_include_directories(dc_circuit_shot PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/engine/sim/src ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(dc_circuit_shot block_textures)
set_target_properties(dc_circuit_shot PROPERTIES FOLDER "tools")

# Creature gallery: every creature model on a grass stage, rendered offscreen to PNGs.
dc_add_executable(creature_gallery
    SOURCES creature_gallery/main.cpp
    DEPS core world meshing worldgen creatures render game_content)
target_include_directories(creature_gallery PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(creature_gallery block_textures)
set_target_properties(creature_gallery PROPERTIES FOLDER "tools")

# Avatar gallery: the player model on a grass stage, rendered offscreen to PNGs.
dc_add_executable(avatar_gallery
    SOURCES avatar_gallery/main.cpp
    DEPS core world meshing render client game_content)
target_include_directories(avatar_gallery PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/engine/client/src ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(avatar_gallery block_textures models)
set_target_properties(avatar_gallery PROPERTIES FOLDER "tools")

# Top-down map of a generated town (headless, writes a PNG).
dc_add_executable(town_map
    SOURCES town_map/main.cpp
    DEPS core world worldgen game_towns game_content)
target_include_directories(town_map PRIVATE ${PROJECT_SOURCE_DIR}/game/content)
set_target_properties(town_map PROPERTIES FOLDER "tools")
if(DC_BUILD_TESTS)
    add_test(NAME smoke.town_map
        COMMAND town_map --size 40 --scale 1 --out ${CMAKE_CURRENT_BINARY_DIR}/smoke_town.png)
endif()

# Headless agent play and regression trials: the real sim (terrain, towns,
# fluids) driven by the agent (game/agent). JSON state and events on stdout.
dc_add_executable(dc_agent
    SOURCES agent_play/main.cpp
    DEPS core world worldgen net sim game_towns game_structures game_content game_agent)
set_target_properties(dc_agent PROPERTIES FOLDER "tools")
if(DC_BUILD_TESTS)
    add_test(NAME smoke.dc_agent COMMAND dc_agent --flat --cmd "goto ~6 ~ ~-4" --cmd "digdown 2" --cmd "goto ~3 ~2 ~0" --max-seconds 60)
endif()
if(DC_BUILD_TESTS)
    # A cheap course from the regression trials on real terrain: dig into a
    # 3-deep hole and climb out. The full set is dc_agent --trials --seeds ...
    add_test(NAME trials.dc_agent.hole COMMAND dc_agent --trials --seeds 3 --only hole-dig-pillar --max-seconds 60)
    set_tests_properties(trials.dc_agent.hole PROPERTIES TIMEOUT 300)
endif()

# Top-down biome map of a world (headless, writes a PNG).
dc_add_executable(biome_map
    SOURCES biome_map/main.cpp
    DEPS core world worldgen game_content)
target_include_directories(biome_map PRIVATE ${PROJECT_SOURCE_DIR}/game/content)
set_target_properties(biome_map PROPERTIES FOLDER "tools")
if(DC_BUILD_TESTS)
    add_test(NAME smoke.biome_map
        COMMAND biome_map --size 64 --scale 16 --out ${CMAKE_CURRENT_BINARY_DIR}/smoke_biomes.png)
endif()

# Biome viewer: a generated biome with trees, plants and towns, rendered offscreen.
dc_add_executable(dc_biome_shot
    SOURCES biome_shot/main.cpp
    DEPS core world meshing worldgen render client game_content game_towns game_structures)
target_include_directories(dc_biome_shot PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/engine/client/src ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(dc_biome_shot block_textures)
set_target_properties(dc_biome_shot PROPERTIES FOLDER "tools")

# Combat capture: a scripted fight (melee pack, then bow at range) with the
# game's content, HUD and hotbar, rendered offscreen to PNGs.
dc_add_executable(dc_combat_shot
    SOURCES combat_shot/main.cpp ${PROJECT_SOURCE_DIR}/game/client/inventory_ui.cpp ${PROJECT_SOURCE_DIR}/game/client/recipe_book.cpp ${PROJECT_SOURCE_DIR}/game/client/combat_hud.cpp
    DEPS core platform world items meshing worldgen net sim render client game_content)
target_include_directories(dc_combat_shot PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/game/client ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(dc_combat_shot block_textures models game_data)

dc_add_executable(dc_item_icons
    SOURCES item_icons/main.cpp
    DEPS core world items render client game_content)
target_include_directories(dc_item_icons PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/engine/client/src ${PROJECT_SOURCE_DIR}/game/content)

dc_add_executable(dc_explore_shot
    SOURCES explore_shot/main.cpp ${PROJECT_SOURCE_DIR}/game/client/inventory_ui.cpp ${PROJECT_SOURCE_DIR}/game/client/recipe_book.cpp ${PROJECT_SOURCE_DIR}/game/client/combat_hud.cpp
        ${PROJECT_SOURCE_DIR}/game/client/explore_hud.cpp
    DEPS core platform world items meshing worldgen net sim render client game_content)
target_include_directories(dc_explore_shot PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/game/client ${PROJECT_SOURCE_DIR}/game/content)
add_dependencies(dc_explore_shot block_textures models game_data)
