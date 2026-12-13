# Shared compile options for every Dante's Cube target.
add_library(dc_build_options INTERFACE)
add_library(dc::build_options ALIAS dc_build_options)

target_compile_features(dc_build_options INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(dc_build_options INTERFACE
        /W4 /permissive- /utf-8 /Zc:__cplusplus /Zc:preprocessor /EHsc)
    target_compile_definitions(dc_build_options INTERFACE
        NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
    if(DC_WARNINGS_AS_ERRORS)
        target_compile_options(dc_build_options INTERFACE /WX)
    endif()
else()
    target_compile_options(dc_build_options INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
        -Wnon-virtual-dtor -Woverloaded-virtual)
    if(DC_WARNINGS_AS_ERRORS)
        target_compile_options(dc_build_options INTERFACE -Werror)
    endif()
endif()

# GLM: radians everywhere, depth 0..1 for Vulkan, no implicit swizzle macros.
target_compile_definitions(dc_build_options INTERFACE
    GLM_FORCE_RADIANS
    GLM_FORCE_DEPTH_ZERO_TO_ONE
    GLM_ENABLE_EXPERIMENTAL
    $<$<CONFIG:Debug>:DC_DEBUG=1>)

# TRACY_ENABLE / TRACY_ON_DEMAND come from the Tracy::TracyClient target that
# dc::core links publicly, so they always match how the client library was built.
if(DC_WITH_TRACY)
    target_compile_definitions(dc_build_options INTERFACE DC_WITH_TRACY=1)
endif()
