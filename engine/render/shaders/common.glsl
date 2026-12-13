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
    // Atmosphere for this camera's depth (render/src/atmosphere.hpp).
    mat4 invViewProj;
    vec4 skyZenith;     // rgb, w = sun disk
    vec4 skyHorizon;    // rgb, w = sky visibility
    vec4 sunDir;        // xyz, w = daylight
    vec4 sunColor;      // rgb, w = vignette
    vec4 ambient;       // rgb, w = exposure
    vec4 blockLight;    // rgb, w = saturation
    vec4 fogColor;      // rgb, w = density
    vec4 grade;         // rgb = tint, w = contrast
    vec4 fogParams;     // x = fog start fraction
    vec4 medium;        // under water / in lava: rgb linear, w = full-fog distance (0 = off)
};

// Dense fog while the camera is inside a fluid (applied after the depth fog).
vec3 applyMedium(ViewData v, vec3 color, float dist) {
    if (v.medium.w <= 0.0)
        return color;
    return mix(color, v.medium.rgb, clamp(dist / v.medium.w, 0.0, 1.0));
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

// ---- Atmosphere -----------------------------------------------------------

// Perceived brightness of a voxel light level 0..15 (fractional after vertex
// interpolation): about 0.82x per level, 0 at level 0. Mirrors lightLevelCurve().
float lightCurve(float level) {
    return level <= 0.0 ? 0.0 : pow(0.82, 15.0 - min(level, 15.0)) * min(level, 1.0);
}

// Fog amount (0..1) at a distance: exponential after fogStart, and always
// complete at the view distance so culled chunks never pop.
float fogAmount(ViewData v, float dist) {
    float viewDist = v.camFrac.w;
    float start = v.fogParams.x * viewDist;
    float f = 1.0 - exp(-v.fogColor.w * max(dist - start, 0.0));
    return max(f, smoothstep(viewDist * 0.8, viewDist, dist));
}

// Sky colour along a camera-relative direction (also the fog colour seen
// through open air at the surface; underground it fades to the fog colour).
vec3 skyColor(ViewData v, vec3 dir) {
    float up = clamp(dir.y, -1.0, 1.0);
    vec3 sky = mix(v.skyHorizon.rgb, v.skyZenith.rgb, pow(clamp(up, 0.0, 1.0), 0.6));
    sky = mix(sky, v.fogColor.rgb, smoothstep(0.05, -0.25, up)); // below the horizon
    float s = max(dot(dir, v.sunDir.xyz), 0.0);
    sky += v.sunColor.rgb * v.skyZenith.w * (smoothstep(0.9993, 0.9996, s) * 4.0 + pow(s, 64.0) * 0.35);
    return mix(v.fogColor.rgb, sky, v.skyHorizon.w);
}

// Colour grade and vignette; input and output are linear RGB.
vec3 gradeColor(ViewData v, vec3 c, vec2 fragPx) {
    c *= v.ambient.w * v.grade.rgb;                                 // exposure, tint
    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = max(mix(vec3(l), c, v.blockLight.w), 0.0);                  // saturation
    vec3 p = sqrt(c);                                               // contrast in a perceptual space
    p = max((p - 0.45) * v.grade.w + 0.45, 0.0);
    c = p * p;
    vec2 uv = (fragPx - v.viewportPx.xy) / v.viewportPx.zw * 2.0 - 1.0;
    c *= 1.0 - v.sunColor.w * smoothstep(0.4, 1.5, dot(uv, uv) * 0.5);
    return c;
}
