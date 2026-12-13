#pragma once
// Basic types shared by every module. Math is GLM so CPU types match GLSL 1:1.

#include <cstddef>
#include <cstdint>

#include <glm/glm.hpp>

namespace dc {

using i8 = std::int8_t;
using i16 = std::int16_t;
using i32 = std::int32_t;
using i64 = std::int64_t;
using u8 = std::uint8_t;
using u16 = std::uint16_t;
using u32 = std::uint32_t;
using u64 = std::uint64_t;
using f32 = float;
using f64 = double;
using usize = std::size_t;

using glm::ivec2;
using glm::ivec3;
using glm::mat3;
using glm::mat4;
using glm::quat;
using glm::uvec2;
using glm::uvec3;
using glm::vec2;
using glm::vec3;
using glm::vec4;

// Coordinate convention (frozen): right-handed, +Y is up, 1 unit = 1 metre = 1 voxel.
// Yaw 0 looks down -Z; positive yaw turns toward -X (counter-clockwise seen from above).
inline constexpr vec3 kUp{0.0f, 1.0f, 0.0f};

// Non-copyable helper base.
struct NonCopyable {
    NonCopyable() = default;
    NonCopyable(const NonCopyable&) = delete;
    NonCopyable& operator=(const NonCopyable&) = delete;
    NonCopyable(NonCopyable&&) = default;
    NonCopyable& operator=(NonCopyable&&) = default;
};

} // namespace dc
