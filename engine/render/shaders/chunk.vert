#version 460
#extension GL_GOOGLE_include_directive : require
#include "common.glsl"

// Vertex pulling: gl_VertexIndex already includes the draw's vertexOffset (the
// chunk's arena position) and gl_InstanceIndex is firstInstance (the chunk slot).

layout(std140, set = 0, binding = 0) uniform Views { ViewData views[kMaxViews]; };
layout(std430, set = 0, binding = 1) readonly buffer Chunks { ChunkGpu chunks[]; };
layout(std430, set = 0, binding = 2) readonly buffer Arena { uvec2 vertices[]; };

layout(push_constant) uniform Push { uint viewIndex; uint layerCount; } pc;

layout(location = 0) out vec3 outUvLayer;
layout(location = 1) out float outAo;
layout(location = 2) out vec3 outRel;          // camera-relative position (fog, distance)
layout(location = 3) out vec2 outLight;        // x = sky light, y = block light (0..15)
layout(location = 4) flat out uint outFace;

const float kAo[4] = float[4](0.35, 0.55, 0.78, 1.00);

void main() {
    ViewData v = views[pc.viewIndex];
    ChunkGpu c = chunks[gl_InstanceIndex];
    uvec2 pv = vertices[gl_VertexIndex];

    // PackedVertex layout: engine/meshing/include/dc/meshing/vertex.hpp
    vec3 local = vec3(float(pv.x & 63u), float((pv.x >> 6) & 63u), float((pv.x >> 12) & 63u));
    uint face = (pv.x >> 18) & 7u;
    uint ao = (pv.x >> 21) & 3u;
    float sky = float(15u - ((pv.x >> 23) & 15u)); // stored as sky shadow: 0 bits = full sky
    float blk = float((pv.x >> 27) & 15u);
    uint layer = min(pv.y & 0xFFFFu, pc.layerCount - 1u);
    vec2 uv = vec2(float((pv.y >> 16) & 63u), float((pv.y >> 22) & 63u));

    vec3 rel = vec3(c.origin.xyz - v.camVoxel.xyz) + local - v.camFrac.xyz;
    gl_Position = v.viewProj * vec4(rel, 1.0);
    outUvLayer = vec3(uv, float(layer));
    outAo = kAo[ao];
    outRel = rel;
    outLight = vec2(sky, blk);
    outFace = min(face, 5u);
}
