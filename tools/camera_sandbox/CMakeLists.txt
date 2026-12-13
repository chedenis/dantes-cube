# WS4 camera sandbox. The camera/line maths is a small library so tests and
# benchmarks use it without SDL; the executable needs a real SDL window.
add_library(dc_camera_sandbox_lib STATIC fly_camera.cpp debug_lines.cpp)
target_include_directories(dc_camera_sandbox_lib PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(dc_camera_sandbox_lib PUBLIC dc::client dc::platform PRIVATE dc::build_options)
set_target_properties(dc_camera_sandbox_lib PROPERTIES FOLDER "tools")

if(DC_WITH_SDL)
    find_package(SDL3 CONFIG REQUIRED)
    dc_add_executable(dc_camera_sandbox SOURCES main.cpp DEPS core platform render client LIBS dc_camera_sandbox_lib SDL3::SDL3)
    set_target_properties(dc_camera_sandbox PROPERTIES FOLDER "tools")
endif()
