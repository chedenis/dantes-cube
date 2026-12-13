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

add_subdirectory(camera_sandbox)
