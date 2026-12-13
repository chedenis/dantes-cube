dc_add_module(tools
    SOURCES
        src/debug_ui.cpp
    DEPS
        core
        platform)

if(DC_WITH_IMGUI)
    # WS6: Dear ImGui with SDL3 + Vulkan backends.
    find_package(imgui CONFIG REQUIRED)
    target_link_libraries(dc_tools PUBLIC imgui::imgui)
    target_compile_definitions(dc_tools PUBLIC DC_WITH_IMGUI=1)
endif()
