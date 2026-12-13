dc_add_module(net
    SOURCES
        src/protocol.cpp
        src/loopback.cpp
        src/gns_transport.cpp
        src/replicator.cpp
        src/client_world.cpp
    DEPS
        core
        world)

if(DC_WITH_GNS)
    # Online play: vcpkg feature 'net', or a GameNetworkingSockets install on CMAKE_PREFIX_PATH.
    find_package(GameNetworkingSockets CONFIG REQUIRED)
    target_link_libraries(dc_net PRIVATE GameNetworkingSockets::static)
    target_compile_definitions(dc_net PRIVATE DC_WITH_GNS=1)
endif()
