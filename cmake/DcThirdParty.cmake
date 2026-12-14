# Third-party libraries owned by WS6 (jobs, profiler, debug UI).
#
# vcpkg provides them in the normal presets (manifest features 'runtime',
# 'profiling', 'debug-ui'). Where a package is not installed, e.g. the
# `system-deps` preset (apt has no enkiTS or Tracy), it is fetched from the
# upstream git tag that matches the vcpkg baseline, so both paths build the
# same versions. Set DC_FETCH_MISSING_DEPS=OFF to require installed packages.

include(FetchContent)

option(DC_FETCH_MISSING_DEPS "Fetch enkiTS/Tracy/ImGui from git when no installed package is found" ON)

# Keep these in step with the vcpkg builtin-baseline (vcpkg.json).
set(DC_ENKITS_TAG v1.12)
set(DC_TRACY_TAG v0.15.0)
set(DC_IMGUI_TAG v1.93.1)

function(dc_require_fetch what)
    if(NOT DC_FETCH_MISSING_DEPS)
        message(FATAL_ERROR "${what} not found and DC_FETCH_MISSING_DEPS is OFF")
    endif()
    message(STATUS "${what}: no installed package, fetching from git")
endfunction()

# ---- enkiTS (job system, always on) -----------------------------------------
find_package(enkiTS CONFIG QUIET)
if(NOT TARGET enkiTS::enkiTS)
    dc_require_fetch(enkiTS)
    set(ENKITS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(ENKITS_BUILD_C_INTERFACE OFF CACHE BOOL "" FORCE)
    set(ENKITS_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(ENKITS_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(enkits
        GIT_REPOSITORY https://github.com/dougbinks/enkiTS.git
        GIT_TAG ${DC_ENKITS_TAG}
        GIT_SHALLOW TRUE
        SYSTEM)
    FetchContent_MakeAvailable(enkits)
    add_library(enkiTS::enkiTS ALIAS enkiTS)
endif()

# ---- Tracy (profiler client) ------------------------------------------------
if(DC_WITH_TRACY)
    find_package(Tracy CONFIG QUIET)
    if(NOT TARGET Tracy::TracyClient)
        dc_require_fetch(Tracy)
        # Same settings as the vcpkg port with feature 'on-demand': zones cost a
        # branch until the Tracy GUI connects, so shipping builds can keep them.
        set(TRACY_ENABLE ON CACHE BOOL "" FORCE)
        set(TRACY_ON_DEMAND ON CACHE BOOL "" FORCE)
        FetchContent_Declare(tracy
            GIT_REPOSITORY https://github.com/wolfpld/tracy.git
            GIT_TAG ${DC_TRACY_TAG}
            GIT_SHALLOW TRUE
            SYSTEM)
        FetchContent_MakeAvailable(tracy)
    endif()
endif()

# ---- Dear ImGui (debug overlay core; SDL3/Vulkan backends come with WS1/WS4) -
if(DC_WITH_IMGUI)
    find_package(imgui CONFIG QUIET)
    if(NOT TARGET imgui::imgui)
        dc_require_fetch(imgui)
        FetchContent_Declare(imgui
            GIT_REPOSITORY https://github.com/ocornut/imgui.git
            GIT_TAG ${DC_IMGUI_TAG}
            GIT_SHALLOW TRUE)
        FetchContent_MakeAvailable(imgui)
        add_library(dc_imgui STATIC
            ${imgui_SOURCE_DIR}/imgui.cpp
            ${imgui_SOURCE_DIR}/imgui_demo.cpp
            ${imgui_SOURCE_DIR}/imgui_draw.cpp
            ${imgui_SOURCE_DIR}/imgui_tables.cpp
            ${imgui_SOURCE_DIR}/imgui_widgets.cpp)
        target_include_directories(dc_imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
        target_compile_features(dc_imgui PUBLIC cxx_std_20)
        add_library(imgui::imgui ALIAS dc_imgui)
    endif()
endif()

# ---- EnTT (entity storage for creatures; header-only, always on) -------------
set(DC_ENTT_TAG v3.14.0)
find_package(EnTT CONFIG QUIET)
if(NOT TARGET EnTT::EnTT)
    dc_require_fetch(EnTT)
    FetchContent_Declare(entt
        GIT_REPOSITORY https://github.com/skypjack/entt.git
        GIT_TAG ${DC_ENTT_TAG}
        GIT_SHALLOW TRUE
        SYSTEM)
    FetchContent_MakeAvailable(entt)
endif()

# ---- cgltf (glTF 2.0 / GLB parsing for dc::assets; single header, always on) --
set(DC_CGLTF_TAG v1.15)
find_path(DC_CGLTF_INCLUDE_DIR cgltf.h)
if(NOT DC_CGLTF_INCLUDE_DIR)
    dc_require_fetch(cgltf)
    FetchContent_Declare(cgltf
        GIT_REPOSITORY https://github.com/jkuhlmann/cgltf.git
        GIT_TAG ${DC_CGLTF_TAG}
        GIT_SHALLOW TRUE)
    FetchContent_GetProperties(cgltf)
    if(NOT cgltf_POPULATED)
        FetchContent_Populate(cgltf)
    endif()
    set(DC_CGLTF_INCLUDE_DIR ${cgltf_SOURCE_DIR} CACHE PATH "cgltf.h directory" FORCE)
endif()
add_library(dc_cgltf INTERFACE)
target_include_directories(dc_cgltf SYSTEM INTERFACE ${DC_CGLTF_INCLUDE_DIR})
add_library(dc::cgltf ALIAS dc_cgltf)

# ---- miniaudio (sound device, mixing, MP3/FLAC/WAV decoding for dc::audio) ---
# Single header. Compiled once into dc_miniaudio without the project warning
# flags (it is third-party C); dc::audio links it privately.
set(DC_MINIAUDIO_TAG 0.11.22)
find_path(DC_MINIAUDIO_INCLUDE_DIR miniaudio.h PATH_SUFFIXES miniaudio)
if(NOT DC_MINIAUDIO_INCLUDE_DIR)
    dc_require_fetch(miniaudio)
    FetchContent_Declare(miniaudio
        GIT_REPOSITORY https://github.com/mackron/miniaudio.git
        GIT_TAG ${DC_MINIAUDIO_TAG}
        GIT_SHALLOW TRUE)
    FetchContent_GetProperties(miniaudio)
    if(NOT miniaudio_POPULATED)
        FetchContent_Populate(miniaudio)
    endif()
    set(DC_MINIAUDIO_INCLUDE_DIR ${miniaudio_SOURCE_DIR} CACHE PATH "miniaudio.h directory" FORCE)
endif()
add_library(dc_miniaudio STATIC ${PROJECT_SOURCE_DIR}/cmake/miniaudio_impl.c)
target_include_directories(dc_miniaudio SYSTEM PUBLIC ${DC_MINIAUDIO_INCLUDE_DIR})
# No Vorbis/Opus (MP3, FLAC and WAV are built in) and no encoders.
target_compile_definitions(dc_miniaudio PUBLIC MA_NO_ENCODING)
if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(dc_miniaudio PUBLIC Threads::Threads ${CMAKE_DL_LIBS} m)
endif()
set_target_properties(dc_miniaudio PROPERTIES FOLDER "third-party" POSITION_INDEPENDENT_CODE ON)
add_library(dc::miniaudio ALIAS dc_miniaudio)
