# Shaders

GLSL compiled to SPIR-V at build time (glslangValidator, Vulkan 1.3) and
embedded in `dc_render` as C++ arrays (`cmake/DcEmbedSpirv.cmake`).

| File | Stage | What |
| --- | --- | --- |
| `common.glsl` | include | `ViewData`, `ChunkGpu` and counter layouts (mirror `view_math.hpp`, `vk_renderer.hpp`) |
| `chunk.vert/.frag` | graphics | Vertex pulling from the mesh arena, texture array, face shade, AO, fog |
| `chunk_fluid.frag` | graphics | Water and lava surfaces: alpha blended, no depth writes, medium fog |
| `cull.comp` | compute | Per-chunk frustum, distance, face-group and two-phase HiZ occlusion culling |
| `hiz_reduce.comp` | compute | One level of a view's conservative depth pyramid |
| `lines.vert/.frag` | graphics | Debug lines, highlight box, crosshair |

`chunk.vert` must decode `dc::meshing::PackedVertex` exactly as documented in
`engine/meshing/include/dc/meshing/vertex.hpp`.
