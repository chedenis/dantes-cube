# Shaders

GLSL sources compiled to SPIR-V at build time (WS1 adds the CMake step).
`chunk.vert` must decode `dc::meshing::PackedVertex` exactly as documented in
`engine/meshing/include/dc/meshing/vertex.hpp`.
