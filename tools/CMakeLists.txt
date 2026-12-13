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

# Renderer demo: draws the 10,000-chunk test world offscreen and writes a PNG.
# It uses renderer internals (offscreen target, test scene), so it sees render/src.
dc_add_executable(dc_render_demo
    SOURCES render_demo/main.cpp
    DEPS core world meshing render)
target_include_directories(dc_render_demo PRIVATE ${PROJECT_SOURCE_DIR}/engine/render/src)
