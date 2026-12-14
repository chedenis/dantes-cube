set(dc_platform_sources
    src/platform_null.cpp
    src/input.cpp
    src/bindings.cpp
    src/input_router.cpp)
if(DC_WITH_SDL)
    list(APPEND dc_platform_sources src/platform_sdl.cpp)
endif()

dc_add_module(platform
    SOURCES
        ${dc_platform_sources}
    DEPS
        core)

if(DC_WITH_SDL)
    # Window::create comes from platform_sdl.cpp, which falls back to the null
    # window when there is no display (CI).
    find_package(SDL3 CONFIG REQUIRED)
    target_link_libraries(dc_platform PRIVATE SDL3::SDL3)
    target_compile_definitions(dc_platform PRIVATE DC_WITH_SDL=1)
endif()
