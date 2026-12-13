dc_add_module(core
    SOURCES
        src/assert.cpp
        src/log.cpp
        src/arena.cpp
        src/jobs.cpp
        src/file.cpp
        src/time.cpp
    PUBLIC_LIBS
        glm::glm)

find_package(Threads REQUIRED)
target_link_libraries(dc_core PUBLIC Threads::Threads)
