find_package(GTest CONFIG QUIET)
if(NOT GTest_FOUND)
    find_package(GTest REQUIRED) # system package (FindGTest module)
endif()
include(GoogleTest)

add_executable(dc_tests
    main.cpp
    core_test.cpp
    world_test.cpp
    meshing_test.cpp
    worldgen_test.cpp
    biomes_test.cpp
    net_test.cpp
    physics_test.cpp
    multiplayer_test.cpp
    sim_test.cpp
    light_test.cpp
    atmosphere_test.cpp
    day_night_test.cpp
    texture_pack_test.cpp
    render_test.cpp
    render_vk_test.cpp
    client_test.cpp
    tools_test.cpp
    platform_test.cpp
    input_router_test.cpp
    camera_sandbox_test.cpp
    assets_test.cpp
    vertex_test.cpp
    gltf_test.cpp
    avatar_test.cpp
    figures_test.cpp
    client_game_test.cpp
    shapes_test.cpp
    mesh_scheduler_test.cpp
    fluid_test.cpp
    creatures_test.cpp
    husbandry_test.cpp
    items_test.cpp
    crafting_test.cpp
    furnace_test.cpp
    trading_test.cpp
    food_test.cpp
    enchanting_test.cpp
    enchanting_ui_test.cpp
    storage_test.cpp
    structures_test.cpp
    hell_test.cpp
    discoveries_test.cpp
    food_plants_test.cpp
    combat_test.cpp
    armour_test.cpp
    shore_test.cpp
    towns_test.cpp
    agent_test.cpp
    inventory_ui_test.cpp
    block_effects_test.cpp
    client_sounds_test.cpp
    mining_tools_test.cpp
    progression_test.cpp
    leaf_drops_test.cpp
    grass_regrowth_test.cpp
    circuits_test.cpp
    doors_test.cpp
    farming_test.cpp
    menus_test.cpp
    sound_names_test.cpp
    signs_test.cpp
    rules_test.cpp
    commands_test.cpp
    progress_test.cpp
    advancements_test.cpp
    audio_test.cpp
    sfx_test.cpp
    effects_test.cpp
    potions_sim_test.cpp
    map_test.cpp
    playtest_fixes_test.cpp
    blind_playtest_test.cpp
    server_thread_test.cpp
    ${PROJECT_SOURCE_DIR}/game/client/inventory_ui.cpp
    ${PROJECT_SOURCE_DIR}/game/client/recipe_book.cpp
    ${PROJECT_SOURCE_DIR}/game/client/sign_ui.cpp
    ${PROJECT_SOURCE_DIR}/game/client/chat_ui.cpp
    ${PROJECT_SOURCE_DIR}/game/client/progress_ui.cpp
    ${PROJECT_SOURCE_DIR}/game/client/menu_ui.cpp
    ${PROJECT_SOURCE_DIR}/game/client/sound_events.cpp
    ${PROJECT_SOURCE_DIR}/game/client/menus.cpp
    ${PROJECT_SOURCE_DIR}/game/client/settings.cpp
    ${PROJECT_SOURCE_DIR}/game/client/worlds.cpp
    ${PROJECT_SOURCE_DIR}/game/client/server_thread.cpp
    ${PROJECT_SOURCE_DIR}/game/client/combat_hud.cpp
    ${PROJECT_SOURCE_DIR}/game/client/explore_hud.cpp)
target_include_directories(dc_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dc_tests PRIVATE
    dc::build_options
    dc::core dc::platform dc::world dc::items dc::meshing dc::worldgen dc::net dc::creatures dc::sim dc::assets dc::audio dc::render dc::tools dc::client
    dc::game_agent
    dc_camera_sandbox_lib
    dc::game_towns dc::game_structures dc::game_content
    GTest::gtest)
# White-box tests of dc::platform's input router and the renderer (allocator,
# culling maths, Vulkan offscreen) see the modules' private src/ headers.
target_include_directories(dc_tests PRIVATE
    ${PROJECT_SOURCE_DIR}/engine/platform/src ${PROJECT_SOURCE_DIR}/engine/render/src ${PROJECT_SOURCE_DIR}/engine/client/src
    ${PROJECT_SOURCE_DIR}/engine/sim/src)
if(DC_WITH_GNS)
    target_compile_definitions(dc_tests PRIVATE DC_WITH_GNS=1) # GNS tests must pass instead of skipping
endif()
target_compile_definitions(dc_tests PRIVATE DC_BLOCK_TEXTURE_DIR="${DC_BLOCK_TEXTURE_DIR}"
    DC_CONTENT_FILE="${PROJECT_SOURCE_DIR}/game/assets/data/content.dcc"
    DC_ADVANCEMENTS_FILE="${PROJECT_SOURCE_DIR}/game/assets/data/advancements.dca"
    DC_AVATAR_GLB="${PROJECT_SOURCE_DIR}/game/assets/models/my_dude.glb"
    DC_TOWNSFOLK_DIR="${PROJECT_SOURCE_DIR}/game/assets/models/townsfolk"
    DC_MUSIC_DIR="${PROJECT_SOURCE_DIR}/game/assets/music"
    DC_SOUNDS_DIR="${PROJECT_SOURCE_DIR}/game/assets/sounds")
add_dependencies(dc_tests block_textures models)
target_include_directories(dc_tests PRIVATE ${PROJECT_SOURCE_DIR}/game/content ${PROJECT_SOURCE_DIR}/game/client)
gtest_discover_tests(dc_tests DISCOVERY_TIMEOUT 60)

# Every public header must compile on its own (include what you use).
# Generates one .cpp per header and builds them all into a library.
file(GLOB_RECURSE DC_PUBLIC_HEADERS CONFIGURE_DEPENDS
    ${PROJECT_SOURCE_DIR}/engine/*/include/dc/*.hpp)
set(selfcontained_sources)
foreach(header IN LISTS DC_PUBLIC_HEADERS)
    if(header MATCHES "/detail/")
        continue()
    endif()
    file(RELATIVE_PATH rel ${PROJECT_SOURCE_DIR}/engine ${header})
    string(REGEX REPLACE "^[^/]+/include/" "" include_path ${rel})
    string(MAKE_C_IDENTIFIER ${include_path} id)
    set(src ${CMAKE_CURRENT_BINARY_DIR}/selfcontained/${id}.cpp)
    file(CONFIGURE OUTPUT ${src} CONTENT "#include \"${include_path}\"\n#include \"${include_path}\" // include guard check\n")
    list(APPEND selfcontained_sources ${src})
endforeach()
add_library(dc_header_selfcontained OBJECT ${selfcontained_sources})
target_link_libraries(dc_header_selfcontained PRIVATE
    dc::build_options dc::core dc::platform dc::world dc::items dc::meshing dc::worldgen dc::net dc::creatures dc::sim dc::assets dc::audio dc::render dc::tools dc::client)

# Painted texture set: build a -DDC_BLOCK_TEXTURE_SRC folder with Ches's painted layers and pack it.
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME texgen.painted_source
         COMMAND Python3::Interpreter -B ${PROJECT_SOURCE_DIR}/tools/texgen/test_texture_source.py)
