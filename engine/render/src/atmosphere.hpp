#pragma once
// Depth-driven atmosphere: sky, sun, fog, light response and colour grading,
// set by the camera's height through a table of depth bands. Bright and warm
// at the surface, then progressively darker, foggier and more desaturated
// with depth, down to red-black murk in hell (art direction: cute overworld,
// darker as you dig).
//
// The table is data: bands are sorted by y (top first) and the camera blends
// smoothly between the two bands around it. Colours are linear RGB.

#include <span>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::render {

struct AtmosphereBand {
    std::string_view name;
    f32 y = 0.0f;               // camera height (metres) where this band applies fully

    vec3 skyZenith{0.0f};       // sky colour straight up
    vec3 skyHorizon{0.0f};      // sky colour at the horizon
    f32 skyVisibility = 1.0f;   // 0 = the sky is replaced by fog (underground)
    vec3 sunColor{1.0f};        // colour of daylight on blocks
    f32 sunDisk = 1.0f;         // brightness of the sun disk in the sky
    f32 daylight = 1.0f;        // scales voxel sky light (sky 15 = full daylight)

    vec3 ambient{0.0f};         // floor light everywhere, even in sealed caves
    vec3 blockLight{1.0f};      // colour of torch/lava light at level 15

    vec3 fogColor{0.5f};
    f32 fogStart = 0.6f;        // fraction of view distance where fog starts
    f32 fogDensity = 0.01f;     // exponential density per metre after fogStart

    vec3 tint{1.0f};            // colour grade multiplier
    f32 saturation = 1.0f;
    f32 contrast = 1.0f;
    f32 exposure = 1.0f;
    f32 vignette = 0.0f;        // 0..1 darkening of the view's corners
};

// Resolved atmosphere for one camera (a blended band without the name).
using Atmosphere = AtmosphereBand;

// The default table: surface, shallows, stone, deep, hell gate, hell, deep hell.
std::span<const AtmosphereBand> defaultDepthBands();

// Blends the bands at camera height y (smoothstep between neighbours, clamped
// at both ends). bands must be sorted by descending y and non-empty.
Atmosphere sampleAtmosphere(std::span<const AtmosphereBand> bands, f32 y);

// A flat, ungraded atmosphere: sky and fog are one colour, fog only at the
// view distance, white full daylight, no ambient, no vignette. Shading is
// then albedo x AO x face shade, which tests can predict.
AtmosphereBand neutralAtmosphere(vec3 background);

// Fixed sun direction (towards the sun, normalised): mid-afternoon.
vec3 sunDirection();

// Day and night (dc/world/day_cycle.hpp) on top of a depth-band atmosphere
// sampled at camera height y. Near the surface the sky turns from plain blue
// through a warm dusk to a deep storybook navy, daylight on blocks drops to a
// cool moonlight (torches then stand out), and dawn reverses it. The change
// fades out with depth (none below the shallows band), so caves look the same
// day and night. timeOfDay < 0 returns `a` unchanged.
Atmosphere applyTimeOfDay(const Atmosphere& a, f32 y, f32 timeOfDay);

// Night vision (status effect), amount 0..1: every block reads as if lit by
// a bright, neutral ambient (darker bands' red and blue casts fade too) and
// fog thins, so caves and nights look like an overcast day. 0 returns `a`.
Atmosphere applyNightVision(const Atmosphere& a, f32 amount);

// Direction towards the sun for a view: the fixed afternoon without a cycle.
vec3 sunDirectionFor(f32 timeOfDay);

// Perceived brightness (0..1) of a voxel light level, as the shaders use it.
f32 lightLevelCurve(u32 level);

// Luminance of linear RGB.
f32 luminance(vec3 c);

} // namespace dc::render
