# dc_add_module(<name> SOURCES <src...> [DEPS <dc modules...>] [PUBLIC_LIBS <libs...>] [PRIVATE_LIBS <libs...>])
#
# Creates the static library dc_<name> (alias dc::<name>) from engine/<name>.
# Public headers live in engine/<name>/include/dc/<name>/ and are included as
# <dc/<name>/header.hpp>. Modules talk to each other only through those headers.
function(dc_add_module name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS;PUBLIC_LIBS;PRIVATE_LIBS" ${ARGN})

    set(target dc_${name})
    add_library(${target} STATIC ${ARG_SOURCES})
    add_library(dc::${name} ALIAS ${target})

    target_include_directories(${target}
        PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
        PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

    target_link_libraries(${target} PRIVATE dc::build_options)

    foreach(dep IN LISTS ARG_DEPS)
        target_link_libraries(${target} PUBLIC dc::${dep})
    endforeach()

    if(ARG_PUBLIC_LIBS)
        target_link_libraries(${target} PUBLIC ${ARG_PUBLIC_LIBS})
    endif()
    if(ARG_PRIVATE_LIBS)
        target_link_libraries(${target} PRIVATE ${ARG_PRIVATE_LIBS})
    endif()

    set_target_properties(${target} PROPERTIES FOLDER "engine")
endfunction()

# dc_add_executable(<name> SOURCES <src...> DEPS <dc modules...>)
function(dc_add_executable name)
    cmake_parse_arguments(ARG "" "" "SOURCES;DEPS;LIBS" ${ARGN})
    add_executable(${name} ${ARG_SOURCES})
    target_link_libraries(${name} PRIVATE dc::build_options)
    foreach(dep IN LISTS ARG_DEPS)
        target_link_libraries(${name} PRIVATE dc::${dep})
    endforeach()
    if(ARG_LIBS)
        target_link_libraries(${name} PRIVATE ${ARG_LIBS})
    endif()
endfunction()
