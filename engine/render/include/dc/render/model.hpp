#pragma once
// Textured triangle models (frozen): player avatars and, later, any creature
// or prop that outgrows the box models in entity.hpp. A model is uploaded once
// (Renderer::addModel) and drawn as many instances per frame as needed
// (Renderer::setModelInstances), in every view, with the same lighting and fog
// as entity boxes. Models are static meshes; the renderer adds a small
// procedural foot-step animation (ModelInstance::walkPhase), and the client
// poses the rest (waddle, bob, lean) through the instance transform.

#include <span>

#include "dc/core/types.hpp"

namespace dc::render {

// Model space: metres, +Y up, feet at y = 0, facing -Z (yaw 0, like the box models).
struct ModelVertex {
    vec3 position{0.0f};
    f32 u = 0.0f;
    vec3 normal{0.0f, 1.0f, 0.0f};
    f32 v = 0.0f; // glTF convention: v = 0 is the top row of the image
};
static_assert(sizeof(ModelVertex) == 32, "ModelVertex must match the std430 layout in model.vert");

struct ModelMesh {
    std::span<const ModelVertex> vertices;
    std::span<const u32> indices; // triangle list, counter-clockwise seen from outside
    // Base colour, either decoded RGBA8 (rgba + width/height) or an encoded
    // PNG/JPEG file (encodedImage). Neither: plain white.
    std::span<const u8> rgba;
    u32 width = 0;
    u32 height = 0;
    std::span<const u8> encodedImage;
    bool doubleSided = true;
    // Vertices below this height (metres) belong to the feet and step with
    // ModelInstance::walkPhase, left (x < 0) and right (x > 0) in opposite
    // phase. 0 = no foot animation.
    f32 footHeight = 0.0f;
};

// Texture alpha (0..255) marks recolourable texels; colour channels hold
// the default colour, and the low 6 bits of alpha the texel's brightness
// relative to the material's base colour: shade = 0.5 + (alpha & 63) / 63.
// Alpha 255 (and anything outside these ranges) is ordinary opaque texture.
inline constexpr u32 kModelSkinAlpha = 64;  // 64..127: skin
inline constexpr u32 kModelHairAlpha = 128; // 128..191: hair, beards, eyebrows

// RGB565 from 8-bit sRGB channels, for ModelInstance::recolor. Never 0 (pure
// black becomes the darkest blue step) so it can't be mistaken for "keep".
constexpr u32 packRgb565(u32 r, u32 g, u32 b) {
    const u32 c = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3);
    return c == 0 ? 1u : c;
}

using ModelId = u32;
inline constexpr ModelId kNoModel = 0;

struct ModelInstance {
    vec4 rotation{0.0f, 0.0f, 0.0f, 1.0f}; // unit quaternion (x, y, z, w), model space -> world
    vec3 position{0.0f};                    // world position of the model origin (feet)
    f32 scale = 1.0f;                       // uniform
    ModelId model = kNoModel;
    u32 tint = 0xFFFFFFFFu;  // RGBA8 multiplied with the texture, R in the low byte (sRGB)
    u32 hiddenInViews = 0u;  // bit i set: not drawn in view i (a first-person player's own body)
    f32 hurt = 0.0f;         // 0..1, flashes red like the box models
    f32 walkPhase = 0.0f;    // radians, advanced by distance walked
    f32 stepHeight = 0.0f;   // metres of foot lift at the top of a step; 0 = feet still
    f32 emissive = 0.0f;     // 0 = lit like blocks, 1 = full bright
    // Skin and hair recolouring for texels the model marks as skin or hair
    // (texture alpha, see kModelSkinAlpha): skin colour as RGB565 (sRGB) in
    // the low 16 bits, hair in the high 16. A zero half keeps the texture's
    // own colour.
    u32 recolor = 0u;
};
static_assert(sizeof(ModelInstance) == 64, "ModelInstance must match the std430 layout in model.vert");

} // namespace dc::render
