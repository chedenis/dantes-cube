#include "dc/platform/input.hpp"

#include <algorithm>

namespace dc::platform {

vec2 InputMapper::applyDeadZone(vec2 stick, f32 deadZone) {
    const f32 len = glm::length(stick);
    if (len <= deadZone || len <= 0.0f)
        return vec2{0.0f};
    const f32 scaled = std::min((len - deadZone) / (1.0f - deadZone), 1.0f);
    return stick * (scaled / len);
}

} // namespace dc::platform
