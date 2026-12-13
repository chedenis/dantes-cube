# Standalone developer tools (executables). The engine-side debug UI lives in engine/tools.
# WS5 adds the world-gen cross-section viewer here (e.g. tools/worldgen_slice/).

# World-gen cross-section viewer (headless, writes a PNG).
dc_add_executable(worldgen_slice
    SOURCES worldgen_slice/main.cpp
    DEPS core world worldgen)
set_target_properties(worldgen_slice PROPERTIES FOLDER "tools")
if(DC_BUILD_TESTS)
    add_test(NAME smoke.worldgen_slice
        COMMAND worldgen_slice --width 64 --depth 200 --out ${CMAKE_CURRENT_BINARY_DIR}/smoke_slice.png)
endif()

# Top-down map of a generated town (headless, writes a PNG).
dc_add_executable(town_map
    SOURCES town_map/main.cpp ${PROJECT_SOURCE_DIR}/game/content/blocks.cpp
            ${PROJECT_SOURCE_DIR}/game/content/surface_blocks.cpp
    DEPS core world worldgen game_towns)
target_include_directories(town_map PRIVATE ${PROJECT_SOURCE_DIR}/game/content)
set_target_properties(town_map PROPERTIES FOLDER "tools")
if(DC_BUILD_TESTS)
    add_test(NAME smoke.town_map
        COMMAND town_map --size 40 --scale 1 --out ${CMAKE_CURRENT_BINARY_DIR}/smoke_town.png)
endif()
