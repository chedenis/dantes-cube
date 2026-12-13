add_subdirectory(content/towns)

dc_add_executable(dantes_cube
    SOURCES client/main.cpp content/blocks.cpp content/surface_blocks.cpp
    DEPS core platform world meshing worldgen net sim render tools client game_towns)
target_include_directories(dantes_cube PRIVATE content)

add_subdirectory(assets)
add_dependencies(dantes_cube block_textures)

# Headless dedicated server: must never link platform, render or client.
dc_add_executable(dantes_cube_server
    SOURCES server/main.cpp content/blocks.cpp content/surface_blocks.cpp
    DEPS core world worldgen net sim game_towns)
target_include_directories(dantes_cube_server PRIVATE content)

if(DC_BUILD_TESTS)
    add_test(NAME smoke.client COMMAND dantes_cube --frames 10 --players 2)
    add_test(NAME smoke.client.tools COMMAND dantes_cube --frames 30 --overlay --stress-jobs)
    add_test(NAME smoke.server COMMAND dantes_cube_server --ticks 30 --fast)
endif()
