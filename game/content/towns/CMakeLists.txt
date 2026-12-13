# Surface towns: a worldgen::FeaturePass used by the client, the dedicated
# server, tools and tests, plus the adapter that makes towns villager
# settlements. Headless (core, world, worldgen, creatures).
add_library(dc_game_towns STATIC
    towns.cpp
    palette.cpp
    structure.cpp
    templates.cpp
    settlements.cpp)
add_library(dc::game_towns ALIAS dc_game_towns)
target_include_directories(dc_game_towns PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dc_game_towns
    PUBLIC dc::core dc::world dc::worldgen dc::creatures
    PRIVATE dc::build_options)
set_target_properties(dc_game_towns PROPERTIES FOLDER "game")
