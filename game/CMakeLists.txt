add_subdirectory(content)
add_subdirectory(content/towns)
add_subdirectory(content/structures)
add_subdirectory(agent)

dc_add_executable(dantes_cube
    SOURCES client/main.cpp client/autopilot.cpp client/agent_input.cpp client/inventory_ui.cpp client/recipe_book.cpp client/sign_ui.cpp client/chat_ui.cpp client/progress_ui.cpp
        client/sound_events.cpp
        client/menu_ui.cpp client/menus.cpp client/settings.cpp client/worlds.cpp client/server_thread.cpp client/combat_hud.cpp
        client/explore_hud.cpp
    DEPS core platform world items meshing worldgen net sim render tools client audio game_towns game_structures game_content game_agent)
target_include_directories(dantes_cube PRIVATE content client)

add_subdirectory(assets)
add_dependencies(dantes_cube block_textures game_data models music sounds)

# Headless dedicated server: must never link platform, render or client.
dc_add_executable(dantes_cube_server
    SOURCES server/main.cpp
    DEPS core world items worldgen net sim game_towns game_structures game_content)
target_include_directories(dantes_cube_server PRIVATE content)
add_dependencies(dantes_cube_server game_data)

if(DC_BUILD_TESTS)
    add_test(NAME smoke.client COMMAND dantes_cube --frames 10 --players 2 --no-save)
    add_test(NAME smoke.client.tools COMMAND dantes_cube --frames 30 --overlay --stress-jobs --no-save)
    add_test(NAME smoke.client.agent COMMAND dantes_cube --frames 60 --no-save --fixed-dt --agent ${CMAKE_CURRENT_SOURCE_DIR}/agent/smoke.txt)
    add_test(NAME smoke.server COMMAND dantes_cube_server --ticks 30 --fast)
endif()
