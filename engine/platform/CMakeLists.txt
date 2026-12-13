dc_add_module(platform
    SOURCES
        src/platform_null.cpp
        src/input.cpp
    DEPS
        core)

if(DC_WITH_SDL)
    # WS4: add src/platform_sdl.cpp here and drop platform_null.cpp from SOURCES.
    find_package(SDL3 CONFIG REQUIRED)
    target_link_libraries(dc_platform PRIVATE SDL3::SDL3)
    target_compile_definitions(dc_platform PRIVATE DC_WITH_SDL=1)
endif()
