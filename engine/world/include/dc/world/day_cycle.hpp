#pragma once
// Day and night (frozen interface). Pure maths shared by the server (spawn
// rules, monsters burning at dawn), the renderer (sky colour, daylight) and
// the HUD clock, so every machine agrees on how bright it is.
//
// Time of day is a fraction of a day in [0, 1):
//   0.00 sunrise, 0.25 noon, 0.50 sunset, 0.75 midnight.
// Day and night are the same length; twilight blends them around sunrise and
// sunset. The server keeps a tick clock (Sim::dayClock) and replicates it;
// time of day = (clock % dayLength) / dayLength.

#include "dc/core/types.hpp"

namespace dc::world {

inline constexpr f32 kSunrise = 0.0f;
inline constexpr f32 kNoon = 0.25f;
inline constexpr f32 kSunset = 0.5f;
inline constexpr f32 kMidnight = 0.75f;
inline constexpr f32 kTwilight = 0.04f; // fraction of a day either side of sunrise and sunset

// Sky light a voxel open to the sky has at night (Minecraft takes 11 off 15).
inline constexpr u32 kNightSkyLight = 4;

// Wraps any time into [0, 1).
f32 wrapTimeOfDay(f32 t);

// Time of day for a tick clock; dayLength 0 = no cycle (always kNoon).
f32 timeOfDayAt(u64 clock, u32 dayLength);

// How much daylight there is: 1 from shortly after sunrise to shortly before
// sunset, 0 through the night, smooth (smoothstep) through twilight.
f32 daylightAt(f32 timeOfDay);

// The sky light level (0..15) of a voxel whose stored sky light is `stored`
// at this daylight: full by day, at most kNightSkyLight at night.
u32 effectiveSkyLight(u32 stored, f32 daylight);

// Direction towards the sun (normalised). It rises in +X, is high (tilted a
// little to +Z) at noon, sets in -X, and is below the horizon at night.
vec3 sunDirectionAt(f32 timeOfDay);

// 24-hour clock for the HUD: sunrise is 06:00, noon 12:00, midnight 00:00.
f32 clockHours(f32 timeOfDay);

} // namespace dc::world
