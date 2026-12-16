# Underground and surface structures (dungeons, mineshafts, ruins, catacombs
# behind the towns' crypt gates; docs/structures.md): a worldgen::FeaturePass
# plus the sim hooks for its loot chests and monster spawners. Headless.
add_library(dc_game_structures STATIC
    structures.cpp
    hell.cpp
    discoveries.cpp)
add_library(dc::game_structures ALIAS dc_game_structures)
target_include_directories(dc_game_structures PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dc_game_structures
    PUBLIC dc::game_content dc::game_towns dc::sim
    PRIVATE dc::build_options)
set_target_properties(dc_game_structures PROPERTIES FOLDER "game")
