add_subdirectory(content/towns)
add_subdirectory(agent)

dc_add_executable(dantes_cube
    SOURCES client/main.cpp client/autopilot.cpp client/agent_input.cpp client/inventory_ui.cpp content/blocks.cpp content/surface_blocks.cpp content/shaped_blocks.cpp content/town_blocks.cpp content/crafting_blocks.cpp
            content/item_content.cpp content/nature_features.cpp
    DEPS core platform world items meshing worldgen net sim render tools client game_towns game_agent)
target_include_directories(dantes_cube PRIVATE content client)

add_subdirectory(assets)
add_dependencies(dantes_cube block_textures game_data models)

# Headless dedicated server: must never link platform, render or client.
dc_add_executable(dantes_cube_server
    SOURCES server/main.cpp content/blocks.cpp content/surface_blocks.cpp content/shaped_blocks.cpp content/town_blocks.cpp content/crafting_blocks.cpp
            content/item_content.cpp content/nature_features.cpp
    DEPS core world items worldgen net sim game_towns)
target_include_directories(dantes_cube_server PRIVATE content)
add_dependencies(dantes_cube_server game_data)

if(DC_BUILD_TESTS)
    add_test(NAME smoke.client COMMAND dantes_cube --frames 10 --players 2 --no-save)
    add_test(NAME smoke.client.tools COMMAND dantes_cube --frames 30 --overlay --stress-jobs --no-save)
    add_test(NAME smoke.client.agent COMMAND dantes_cube --frames 60 --no-save --fixed-dt --agent ${CMAKE_CURRENT_SOURCE_DIR}/agent/smoke.txt)
    add_test(NAME smoke.server COMMAND dantes_cube_server --ticks 30 --fast)
endif()
