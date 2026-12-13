// Climate field and biome tint, the GLSL twin of dc::worldgen::sampleClimate
// (engine/worldgen/src/biome.cpp). Keep the two in step; the shader copy only
// colours grass, leaves and water, so tiny float differences do not matter.
//
// Needs `climate` (ClimateGpu) in scope: see chunk.frag's TextureMeta.

struct ClimateGpu {
    uvec4 seedsA;  // temperature, humidity, variety, mountains
    uvec4 seedsB;  // x = warp seed, y = enabled
    vec4 cellA;    // cell sizes, same order as seedsA
    vec4 cellB;    // x = warp cell size, y = warp amplitude, z = spawn radius
    vec4 plants[25]; // multipliers over (humidity row, temperature column), 5x5
    vec4 water[25];  // rgb = multiplier, a = lagoon weight
};

uint climateHash(int x, int z, uint seed) {
    uint h = uint(x) * 0x8da6b343u ^ uint(z) * 0xcb1ab31fu ^ seed * 0x9e3779b9u;
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

float climateLattice(int x, int z, uint seed) {
    return float(climateHash(x, z, seed) >> 8) * (2.0 / 16777216.0) - 1.0;
}

float climateValue(vec2 p, uint seed) {
    vec2 i = floor(p);
    vec2 f = p - i;
    f = f * f * (3.0 - 2.0 * f);
    ivec2 c = ivec2(i);
    float a = climateLattice(c.x, c.y, seed), b = climateLattice(c.x + 1, c.y, seed);
    float d = climateLattice(c.x, c.y + 1, seed), e = climateLattice(c.x + 1, c.y + 1, seed);
    return mix(mix(a, b, f.x), mix(d, e, f.x), f.y);
}

float climateFbm(vec2 p, uint seed, float cell) {
    vec2 q = p * (1.0 / cell);
    return 0.60 * climateValue(q, seed) + 0.28 * climateValue(q * 2.3, seed + 1u) +
           0.12 * climateValue(q * 5.1, seed + 2u);
}

// x = temperature, y = humidity (about -1..1).
vec2 sampleClimate(ClimateGpu c, vec2 p) {
    vec2 w = p / c.cellB.x;
    vec2 wp = p + c.cellB.y * vec2(climateValue(w, c.seedsB.x), climateValue(w + vec2(17.31, -9.73), c.seedsB.x + 7u));
    vec2 th = clamp(1.7 * vec2(climateFbm(wp, c.seedsA.x, c.cellA.x), climateFbm(wp, c.seedsA.y, c.cellA.y)), -1.0, 1.0);
    if (c.cellB.z > 0.0) {
        float keep = smoothstep(0.5 * c.cellB.z, c.cellB.z, length(p));
        th = th * keep + vec2(0.05, -0.15) * (1.0 - keep);
    }
    return th;
}

// Multiplier for a biome-tinted texel at world XZ `p` (1 = the pack's default).
vec3 climateTint(ClimateGpu c, vec2 p, bool water) {
    if (c.seedsB.y == 0u)
        return vec3(1.0);
    vec2 g = clamp((sampleClimate(c, p) + 1.0) * 2.0, 0.0, 3.999); // 5x5 table coordinates
    ivec2 i = ivec2(g);
    vec2 f = g - vec2(i);
    int k = i.y * 5 + i.x;
    vec3 a = water ? c.water[k].rgb : c.plants[k].rgb, b = water ? c.water[k + 1].rgb : c.plants[k + 1].rgb;
    vec3 d = water ? c.water[k + 5].rgb : c.plants[k + 5].rgb, e = water ? c.water[k + 6].rgb : c.plants[k + 6].rgb;
    return mix(mix(a, b, f.x), mix(d, e, f.x), f.y);
}

// 0..1: how much tropical lagoon water replaces the default water at `p`.
float climateLagoon(ClimateGpu c, vec2 p) {
    if (c.seedsB.y == 0u || c.seedsB.w == 0u)
        return 0.0;
    vec2 g = clamp((sampleClimate(c, p) + 1.0) * 2.0, 0.0, 3.999);
    ivec2 i = ivec2(g);
    vec2 f = g - vec2(i);
    int k = i.y * 5 + i.x;
    float w = mix(mix(c.water[k].a, c.water[k + 1].a, f.x), mix(c.water[k + 5].a, c.water[k + 6].a, f.x), f.y);
    // The table steps 0.5 in temperature; sharpen so temperate swamps and
    // forests keep the cobalt and the turquoise starts where hot biomes do.
    return smoothstep(0.6, 1.0, w);
}
