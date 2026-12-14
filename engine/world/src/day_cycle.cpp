#include "dc/world/day_cycle.hpp"

#include <algorithm>
#include <cmath>

namespace dc::world {

f32 wrapTimeOfDay(f32 t) {
    if (!std::isfinite(t))
        return 0.0f;
    t -= std::floor(t);
    return t >= 1.0f ? 0.0f : t;
}

f32 timeOfDayAt(u64 clock, u32 dayLength) {
    if (dayLength == 0)
        return kNoon;
    return static_cast<f32>(static_cast<f64>(clock % dayLength) / static_cast<f64>(dayLength));
}

namespace {
f32 smooth(f32 e0, f32 e1, f32 x) {
    const f32 t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}
} // namespace

f32 daylightAt(f32 timeOfDay) {
    const f32 t = wrapTimeOfDay(timeOfDay);
    // Distance (in days) from the nearer of sunrise/sunset, signed: + inside the day.
    if (t <= kNoon + 0.25f) {
        // Day half [0, 0.5]: rises through sunrise, falls through sunset.
        const f32 fromEdge = std::min(t - kSunrise, kSunset - t);
        return smooth(-kTwilight, kTwilight, fromEdge);
    }
    // Night half (0.5, 1): distance below the horizon.
    const f32 below = std::min(t - kSunset, 1.0f - t);
    return smooth(-kTwilight, kTwilight, -below);
}

u32 effectiveSkyLight(u32 stored, f32 daylight) {
    stored = std::min(stored, 15u);
    const f32 d = std::clamp(daylight, 0.0f, 1.0f);
    const f32 cap = static_cast<f32>(kNightSkyLight) + (15.0f - static_cast<f32>(kNightSkyLight)) * d;
    return std::min(stored, static_cast<u32>(std::lround(cap)));
}

vec3 sunDirectionAt(f32 timeOfDay) {
    const f32 a = wrapTimeOfDay(timeOfDay) * 6.28318531f; // 0 = horizon east, pi/2 = overhead
    return glm::normalize(vec3(std::cos(a), std::sin(a), 0.3f * std::sin(a) + 0.15f));
}

f32 clockHours(f32 timeOfDay) {
    const f32 h = wrapTimeOfDay(timeOfDay) * 24.0f + 6.0f;
    return h >= 24.0f ? h - 24.0f : h;
}

} // namespace dc::world
