# Assets: file formats for content that is not voxels (glTF/GLB models).
# Pure CPU code on top of core; the client uses it, sim and server do not.
dc_add_module(assets
    SOURCES
        src/gltf.cpp
    DEPS
        core
    PRIVATE_LIBS
        dc::cgltf)
