#include "atmosphere.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "dc/world/day_cycle.hpp"

namespace dc::render {
namespace {

// Linear RGB from sRGB 0..255 (keeps the table readable).
f32 lin(f32 c8) {
    const f32 c = c8 / 255.0f;
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}
vec3 srgb(f32 r, f32 g, f32 b) { return vec3(lin(r), lin(g), lin(b)); }

// Heights follow worldgen's strata: surface near 0, hell from y = -512, and
// 96 m circles of hell below that (each deeper one darker).
const std::array<AtmosphereBand, 7> kBands = {{
    {.name = "surface", .y = -4.0f,
     // Plain light-blue sky (Ches): one colour, no gradient, no clouds, no sun disk.
     .skyZenith = srgb(150, 205, 250), .skyHorizon = srgb(150, 205, 250), .skyVisibility = 1.0f,
     .sunColor = srgb(255, 244, 222), .sunDisk = 0.0f, .daylight = 1.0f,
     .ambient = vec3(0.025f, 0.025f, 0.035f), .blockLight = srgb(255, 200, 130),
     .fogColor = srgb(150, 205, 250), .fogStart = 0.55f, .fogDensity = 0.004f,
     .tint = vec3(1.02f, 1.0f, 0.98f), .saturation = 1.0f, .contrast = 1.0f, .exposure = 1.05f, .vignette = 0.0f},
    {.name = "shallows", .y = -40.0f,
     .skyZenith = srgb(70, 110, 160), .skyHorizon = srgb(150, 150, 150), .skyVisibility = 0.6f,
     .sunColor = srgb(230, 220, 205), .sunDisk = 0.3f, .daylight = 0.8f,
     .ambient = vec3(0.03f, 0.03f, 0.036f), .blockLight = srgb(255, 195, 125),
     .fogColor = srgb(78, 72, 68), .fogStart = 0.45f, .fogDensity = 0.008f,
     .tint = vec3(1.0f, 0.98f, 0.96f), .saturation = 1.0f, .contrast = 1.03f, .exposure = 1.0f, .vignette = 0.1f},
    {.name = "stone", .y = -160.0f,
     .skyZenith = srgb(40, 46, 60), .skyHorizon = srgb(40, 44, 52), .skyVisibility = 0.0f,
     .sunColor = srgb(190, 195, 210), .sunDisk = 0.0f, .daylight = 0.5f,
     .ambient = vec3(0.03f, 0.031f, 0.04f), .blockLight = srgb(255, 190, 120),
     .fogColor = srgb(34, 36, 44), .fogStart = 0.3f, .fogDensity = 0.015f,
     .tint = vec3(0.95f, 0.97f, 1.03f), .saturation = 0.85f, .contrast = 1.06f, .exposure = 0.95f, .vignette = 0.25f},
    {.name = "deep", .y = -400.0f,
     .skyZenith = srgb(18, 14, 24), .skyHorizon = srgb(18, 14, 24), .skyVisibility = 0.0f,
     .sunColor = srgb(170, 160, 190), .sunDisk = 0.0f, .daylight = 0.25f,
     .ambient = vec3(0.03f, 0.024f, 0.04f), .blockLight = srgb(255, 180, 110),
     .fogColor = srgb(22, 17, 30), .fogStart = 0.2f, .fogDensity = 0.02f,
     .tint = vec3(0.95f, 0.9f, 1.02f), .saturation = 0.72f, .contrast = 1.1f, .exposure = 0.9f, .vignette = 0.4f},
    {.name = "hell gate", .y = -520.0f,
     .skyZenith = srgb(40, 8, 4), .skyHorizon = srgb(40, 8, 4), .skyVisibility = 0.0f,
     .sunColor = srgb(200, 90, 60), .sunDisk = 0.0f, .daylight = 0.15f,
     .ambient = vec3(0.06f, 0.016f, 0.008f), .blockLight = srgb(255, 150, 80),
     .fogColor = srgb(54, 14, 8), .fogStart = 0.12f, .fogDensity = 0.015f,
     .tint = vec3(1.12f, 0.86f, 0.78f), .saturation = 0.95f, .contrast = 1.15f, .exposure = 0.95f, .vignette = 0.5f},
    {.name = "hell", .y = -700.0f,
     .skyZenith = srgb(58, 12, 6), .skyHorizon = srgb(58, 12, 6), .skyVisibility = 0.0f,
     .sunColor = srgb(170, 50, 30), .sunDisk = 0.0f, .daylight = 0.1f,
     .ambient = vec3(0.1f, 0.02f, 0.01f), .blockLight = srgb(255, 130, 60),
     .fogColor = srgb(58, 12, 6), .fogStart = 0.1f, .fogDensity = 0.012f,
     .tint = vec3(1.2f, 0.78f, 0.7f), .saturation = 1.0f, .contrast = 1.2f, .exposure = 0.9f, .vignette = 0.6f},
    {.name = "deep hell", .y = -1100.0f,
     .skyZenith = srgb(34, 5, 3), .skyHorizon = srgb(34, 5, 3), .skyVisibility = 0.0f,
     .sunColor = srgb(140, 30, 20), .sunDisk = 0.0f, .daylight = 0.06f,
     .ambient = vec3(0.07f, 0.012f, 0.006f), .blockLight = srgb(255, 115, 50),
     .fogColor = srgb(34, 5, 3), .fogStart = 0.06f, .fogDensity = 0.02f,
     .tint = vec3(1.25f, 0.72f, 0.66f), .saturation = 0.95f, .contrast = 1.25f, .exposure = 0.85f, .vignette = 0.7f},
}};

template <typename T>
T blend(const T& a, const T& b, f32 t) {
    return a + (b - a) * t;
}

} // namespace

std::span<const AtmosphereBand> defaultDepthBands() { return kBands; }

Atmosphere sampleAtmosphere(std::span<const AtmosphereBand> bands, f32 y) {
    if (bands.empty())
        return {};
    if (y >= bands.front().y)
        return bands.front();
    if (y <= bands.back().y)
        return bands.back();
    usize i = 0;
    while (i + 1 < bands.size() && bands[i + 1].y > y)
        ++i;
    const AtmosphereBand& a = bands[i];
    const AtmosphereBand& b = bands[i + 1];
    f32 t = (a.y - y) / std::max(a.y - b.y, 1e-3f);
    t = t * t * (3.0f - 2.0f * t);
    Atmosphere r;
    r.name = t < 0.5f ? a.name : b.name;
    r.y = y;
    r.skyZenith = blend(a.skyZenith, b.skyZenith, t);
    r.skyHorizon = blend(a.skyHorizon, b.skyHorizon, t);
    r.skyVisibility = blend(a.skyVisibility, b.skyVisibility, t);
    r.sunColor = blend(a.sunColor, b.sunColor, t);
    r.sunDisk = blend(a.sunDisk, b.sunDisk, t);
    r.daylight = blend(a.daylight, b.daylight, t);
    r.ambient = blend(a.ambient, b.ambient, t);
    r.blockLight = blend(a.blockLight, b.blockLight, t);
    r.fogColor = blend(a.fogColor, b.fogColor, t);
    r.fogStart = blend(a.fogStart, b.fogStart, t);
    r.fogDensity = blend(a.fogDensity, b.fogDensity, t);
    r.tint = blend(a.tint, b.tint, t);
    r.saturation = blend(a.saturation, b.saturation, t);
    r.contrast = blend(a.contrast, b.contrast, t);
    r.exposure = blend(a.exposure, b.exposure, t);
    r.vignette = blend(a.vignette, b.vignette, t);
    return r;
}

AtmosphereBand neutralAtmosphere(vec3 background) {
    AtmosphereBand b;
    b.name = "neutral";
    b.skyZenith = b.skyHorizon = b.fogColor = background;
    b.skyVisibility = 0.0f;
    b.sunDisk = 0.0f;
    b.sunColor = vec3(1.0f);
    b.daylight = 1.0f;
    b.ambient = vec3(0.0f);
    b.blockLight = vec3(1.0f);
    b.fogStart = 1.0f;
    b.fogDensity = 0.0f;
    return b;
}

vec3 sunDirection() { return glm::normalize(vec3(0.45f, 0.8f, 0.3f)); }

vec3 sunDirectionFor(f32 timeOfDay) {
    return timeOfDay < 0.0f ? sunDirection() : world::sunDirectionAt(timeOfDay);
}

Atmosphere applyTimeOfDay(const Atmosphere& a, f32 y, f32 timeOfDay) {
    if (timeOfDay < 0.0f)
        return a;
    // How much of the sky this camera sees: 1 at the surface band, 0 by the shallows.
    const f32 surfaceY = kBands[0].y, shallowsY = kBands[1].y;
    f32 surface = std::clamp((y - shallowsY) / (surfaceY - shallowsY), 0.0f, 1.0f);
    surface = surface * surface * (3.0f - 2.0f * surface);
    if (surface <= 0.0f)
        return a;
    const f32 day = world::daylightAt(timeOfDay);
    const f32 night = (1.0f - day) * surface;
    // Dusk and dawn glow peaks halfway through twilight.
    const f32 glow = (1.0f - std::abs(2.0f * day - 1.0f)) * surface;

    const vec3 nightZenith = srgb(20, 28, 64), nightHorizon = srgb(40, 52, 96);
    const vec3 duskZenith = srgb(118, 132, 196), duskHorizon = srgb(250, 172, 128);
    const vec3 moon = srgb(150, 172, 240);

    Atmosphere r = a;
    r.skyZenith = blend(blend(a.skyZenith, nightZenith, night), duskZenith, glow * 0.6f);
    r.skyHorizon = blend(blend(a.skyHorizon, nightHorizon, night), duskHorizon, glow * 0.7f);
    r.fogColor = blend(blend(a.fogColor, nightHorizon, night), duskHorizon, glow * 0.5f);
    // Moonlit nights stay readable (a cute game, not a horror one): about a
    // quarter of daylight, cool blue, plus a little extra blue ambient.
    r.daylight = a.daylight * (1.0f - 0.8f * night);
    r.sunColor = blend(blend(a.sunColor, moon, night), srgb(255, 196, 150), glow * 0.5f);
    r.ambient = a.ambient + vec3(0.008f, 0.012f, 0.03f) * night;
    r.saturation = a.saturation * (1.0f - 0.15f * night);
    return r;
}

Atmosphere applyNightVision(const Atmosphere& a, f32 amount) {
    amount = std::clamp(amount, 0.0f, 1.0f);
    if (amount <= 0.0f)
        return a;
    Atmosphere r = a;
    r.ambient = blend(a.ambient, glm::max(a.ambient, vec3(0.55f, 0.57f, 0.6f)), amount);
    r.fogDensity = a.fogDensity * (1.0f - 0.7f * amount);
    r.saturation = blend(a.saturation, std::max(a.saturation, 0.9f), amount);
    return r;
}

f32 lightLevelCurve(u32 level) {
    // Roughly 0.82x per level below 15; 0 is fully dark (ambient covers it).
    if (level == 0)
        return 0.0f;
    return std::pow(0.82f, static_cast<f32>(15u - std::min(level, 15u)));
}

f32 luminance(vec3 c) { return glm::dot(c, vec3(0.2126f, 0.7152f, 0.0722f)); }

} // namespace dc::render
