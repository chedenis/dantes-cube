dc_add_module(tools
    SOURCES
        src/debug_ui.cpp
    DEPS
        core
        platform)

if(DC_WITH_IMGUI)
    # imgui::imgui comes from cmake/DcThirdParty.cmake (vcpkg or git fallback).
    # Backends (SDL3, Vulkan) are added by WS4/WS1 when the overlay is drawn on screen.
    target_link_libraries(dc_tools PUBLIC imgui::imgui)
    target_compile_definitions(dc_tools PUBLIC DC_WITH_IMGUI=1)
endif()
