# Agent play: route planning, a player-driving agent with stuck detection and
# recovery, text/JSON reports, and a headless driver against the Sim. Used by
# the game client (--agent), the dc_agent tool and tests. Headless: no
# platform, render or client dependencies.
add_library(dc_game_agent STATIC
    nav.cpp
    agent.cpp
    report.cpp
    sim_driver.cpp)
add_library(dc::game_agent ALIAS dc_game_agent)
target_include_directories(dc_game_agent PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dc_game_agent
    PUBLIC dc::core dc::world dc::net dc::sim
    PRIVATE dc::build_options)
set_target_properties(dc_game_agent PROPERTIES FOLDER "game")
