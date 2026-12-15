#pragma once
// Box models for creatures, villagers and remote players, and posing them for
// drawing. A model is a handful of coloured boxes in model space (metres, feet
// at the origin, facing -Z like yaw 0), each hung on a bone that the pose
// animates: legs swing with the walk cycle, heads bob, tails and fins wag,
// wings flap. Pure CPU code with no renderer dependency; PosedBox has the same
// layout as render::EntityBox so the client can hand the list over directly.

#include <array>
#include <vector>

#include "dc/core/types.hpp"

namespace dc::creatures {

enum class Anim : u8 {
    Idle = 0, Walk, Run, Swim, Fly, Hop, Graze, Hide, Attack, Hurt, Talk, Roost, Dead,
    Sit, // pets told to stay: haunches down, front legs straight
    Sleep, // villagers in bed at night: lying on their back
    Count
};

enum class Bone : u8 {
    Body = 0, Head, LegFrontLeft, LegFrontRight, LegBackLeft, LegBackRight, ArmLeft, ArmRight,
    Tail, WingLeft, WingRight, FinLeft, FinRight, Lure, Count
};

struct ModelPart {
    vec3 min{0.0f};
    vec3 max{0.0f};
    vec3 pivot{0.0f};    // the joint the bone rotates around (model space)
    u32 color = 0xFFFFFFFFu; // RGBA8, R in the low byte; ignored when paletteSlot > 0
    Bone bone = Bone::Body;
    u8 paletteSlot = 0;  // 1..3: take the colour from the variant's palette
    f32 emissive = 0.0f; // glowing eyes, lures, lava creatures
    bool fleece = false; // wool: hidden while the creature is sheared
};

struct Model {
    std::vector<ModelPart> parts;
    // Colour variants (EntityState::variant picks one); each fills palette slots 1..3.
    std::vector<std::array<u32, 3>> palettes;
    f32 scale = 1.0f;
};

struct PosedBox {
    vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // quaternion x, y, z, w
    vec3 center{0.0f};
    u32 color = 0xFFFFFFFFu;
    vec3 halfExtents{0.5f};
    f32 emissive = 0.0f;
};
static_assert(sizeof(PosedBox) == 48);

struct PoseInput {
    vec3 position{0.0f}; // feet
    f32 yaw = 0.0f;
    f32 pitch = 0.0f;    // swimmers and fliers tilt with their velocity; players look up and down
    Anim anim = Anim::Idle;
    u8 variant = 0;
    f32 time = 0.0f;      // seconds, for idle breathing and fin wiggle
    f32 walkPhase = 0.0f; // radians, advanced by distance travelled
    f32 hurt = 0.0f;      // 0..1, flashes red
    // 0..1 (EntityState::growth / 255): babies are drawn about half size, with
    // a head a little bigger for their body.
    f32 growth = 1.0f;
    bool sheared = false; // leave out ModelPart::fleece parts
};

// Appends one PosedBox per model part.
void poseModel(const Model& model, const PoseInput& pose, std::vector<PosedBox>& out);

// RGBA8 from 0..255 channels, R in the low byte.
constexpr u32 rgba(u32 r, u32 g, u32 b, u32 a = 255) { return r | (g << 8) | (b << 16) | (a << 24); }

} // namespace dc::creatures
