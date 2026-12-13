# Standalone developer tools (executables). The engine-side debug UI lives in engine/tools.
# WS5 adds the world-gen cross-section viewer here (e.g. tools/worldgen_slice/).

# Renderer demo: draws the 10,000-chunk test world offscreen and writes a PNG.
# It uses renderer internals (offscreen target, test scene), so it sees render/src.
dc_add_executable(dc_render_demo
    SOURCES render_demo/main.cpp
    DEPS core world meshing render)
target_include_directories(dc_render_demo PRIVATE ${PROJECT_SOURCE_DIR}/engine/render/src)
# --scene depths loads the block PNGs straight from the source tree.
target_compile_definitions(dc_render_demo PRIVATE
    DC_SOURCE_BLOCK_TEXTURES="${PROJECT_SOURCE_DIR}/game/assets/textures/blocks")
