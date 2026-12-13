// Shared declarations. Layouts mirror engine/render/src/view_math.hpp (GpuView)
// and vk_renderer.cpp (GpuChunk, DrawCounters).

const int kChunkSize = 32;
const uint kMaxViews = 4u;

struct ViewData {
    mat4 viewProj;      // camera-relative: proj * rotation(view)
    vec4 frustum[6];    // inward planes, camera-relative
    ivec4 camVoxel;     // xyz = floor(camera), w = view index
    vec4 camFrac;       // xyz = camera - camVoxel, w = view distance
    vec4 viewportPx;    // x, y, w, h
    vec4 hiz;           // mip0 width, height, mip count, reverse-Z flag
    vec4 fog;           // medium fog (under water, in lava): rgb linear, w = full-fog distance (0 = off)
};

const vec3 kFogColor = vec3(0.30, 0.22, 0.20); // linear; matches the clear colour

// Distance fog, or the dense medium fog when the camera is under water / in lava.
vec3 applyFog(vec3 color, float dist, ViewData v) {
    if (v.fog.w > 0.0)
        return mix(color, v.fog.rgb, clamp(dist / v.fog.w, 0.0, 1.0));
    float far = v.camFrac.w;
    return mix(color, kFogColor, smoothstep(far * 0.6, far, dist));
}

struct ChunkGpu {
    ivec4 origin;       // xyz = chunk origin in voxels, w = 1 when resident
    uvec4 a;            // x = first quad in the arena, yzw = quads of faces 0..2
    uvec4 b;            // xyz = quads of faces 3..5, w = total quads
};

// Per-view counters; the first word is the indirect draw count.
const uint kCounterDraws = 0u;
const uint kCounterChunksEarly = 1u;
const uint kCounterChunksLate = 2u;
const uint kCounterQuads = 3u;
const uint kCounterFrustum = 4u;
const uint kCounterOverflow = 5u;
const uint kCounterOccluded = 6u;
const uint kCountersPerView = 16u;

uint faceQuads(ChunkGpu c, uint f) {
    return f < 3u ? c.a[f + 1u] : c.b[f - 3u];
}
