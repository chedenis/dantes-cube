dc_add_module(core
    SOURCES
        src/assert.cpp
        src/log.cpp
        src/arena.cpp
        src/jobs.cpp
        src/frame_arenas.cpp
        src/file.cpp
        src/time.cpp
    PUBLIC_LIBS
        glm::glm
    PRIVATE_LIBS
        enkiTS::enkiTS)

find_package(Threads REQUIRED)
target_link_libraries(dc_core PUBLIC Threads::Threads)

if(DC_WITH_TRACY)
    # Public: dc/core/profile.hpp includes <tracy/Tracy.hpp> for every module.
    target_link_libraries(dc_core PUBLIC Tracy::TracyClient)
endif()
