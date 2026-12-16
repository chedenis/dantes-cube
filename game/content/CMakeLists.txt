# Game content shared by the client, the dedicated server, tools, tests and
# benchmarks: block registration (core, surface, towns, crafting, biomes),
# the nature feature pass (trees and plants per biome) and the item content
# loader and the growth rules (saplings, crops). Headless: core, world, worldgen, items and
# the sim's GrowthRules interface.
add_library(dc_game_content STATIC
    blocks.cpp
    surface_blocks.cpp
    town_blocks.cpp
    crafting_blocks.cpp
    shaped_blocks.cpp
    biome_blocks.cpp
    ore_blocks.cpp
    sapling_blocks.cpp
    sign_blocks.cpp
    crop_blocks.cpp
    food_blocks.cpp
    enchanting_blocks.cpp
    husbandry_blocks.cpp
    storage_blocks.cpp
    structure_blocks.cpp
    brewing_blocks.cpp
    hell_blocks.cpp
    plant_blocks.cpp
    trading_blocks.cpp
    discovery_blocks.cpp
    nature_features.cpp
    item_content.cpp)
add_library(dc::game_content ALIAS dc_game_content)
target_include_directories(dc_game_content PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dc_game_content
    PUBLIC dc::core dc::world dc::worldgen dc::items dc::sim
    PRIVATE dc::build_options)
set_target_properties(dc_game_content PROPERTIES FOLDER "game")
