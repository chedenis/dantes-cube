#include "item_quads.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace dc::client {
namespace {

using world::Face;

// Unit cube corners per face, counter-clockwise seen from outside, starting
// at the face's top-left texel (uv 0,0) as seen from outside with +Y up.
struct FaceCorners {
    Face face;
    std::array<vec3, 4> c; // in [-0.5, 0.5]^3
};
constexpr std::array<FaceCorners, 6> kFaces = {{
    {Face::PosX, {vec3(0.5f, 0.5f, 0.5f), vec3(0.5f, -0.5f, 0.5f), vec3(0.5f, -0.5f, -0.5f), vec3(0.5f, 0.5f, -0.5f)}},
    {Face::NegX, {vec3(-0.5f, 0.5f, -0.5f), vec3(-0.5f, -0.5f, -0.5f), vec3(-0.5f, -0.5f, 0.5f), vec3(-0.5f, 0.5f, 0.5f)}},
    {Face::PosY, {vec3(-0.5f, 0.5f, -0.5f), vec3(-0.5f, 0.5f, 0.5f), vec3(0.5f, 0.5f, 0.5f), vec3(0.5f, 0.5f, -0.5f)}},
    {Face::NegY, {vec3(-0.5f, -0.5f, 0.5f), vec3(-0.5f, -0.5f, -0.5f), vec3(0.5f, -0.5f, -0.5f), vec3(0.5f, -0.5f, 0.5f)}},
    {Face::PosZ, {vec3(-0.5f, 0.5f, 0.5f), vec3(-0.5f, -0.5f, 0.5f), vec3(0.5f, -0.5f, 0.5f), vec3(0.5f, 0.5f, 0.5f)}},
    {Face::NegZ, {vec3(0.5f, 0.5f, -0.5f), vec3(0.5f, -0.5f, -0.5f), vec3(-0.5f, -0.5f, -0.5f), vec3(-0.5f, 0.5f, -0.5f)}},
}};
// uv for corners in the order above: top-left, bottom-left, bottom-right, top-right.
constexpr std::array<vec2, 4> kFaceUv = {vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0)};

vec3 turn(vec3 p, f32 c, f32 s) { return {p.x * c - p.z * s, p.y, p.x * s + p.z * c}; }

} // namespace

i32 itemTextureLayer(const world::BlockRegistry& registry, std::string_view itemName) {
    const auto names = registry.textureNames();
    for (usize i = 0; i < names.size(); ++i)
        if (names[i] == itemName)
            return static_cast<i32>(i);
    return -1;
}

void appendBlockCube(std::vector<render::WorldQuad>& out, const world::BlockRegistry& registry,
                     world::BlockId block, vec3 center, f32 size, f32 yaw, u32 viewMask) {
    const f32 c = std::cos(yaw), s = std::sin(yaw);
    for (const FaceCorners& f : kFaces) {
        render::WorldQuad q;
        for (u32 i = 0; i < 4; ++i) {
            q.pos[i] = center + turn(f.c[i] * size, c, s);
            q.uv[i] = kFaceUv[i];
        }
        q.texture = render::UiTexture::Block;
        q.layer = registry.texture(block, f.face);
        q.viewMask = viewMask;
        out.push_back(q);
    }
}

void appendItemPickup(std::vector<render::WorldQuad>& out, const items::Content& content,
                      const world::BlockRegistry& registry, items::ItemId item, u16 count, vec3 position,
                      f32 time) {
    if (!content.items.valid(item))
        return;
    const items::ItemDesc& d = content.items.info(item);
    // Spin and bob, out of phase per position so a pile doesn't move in lockstep.
    const f32 phase = position.x * 1.3f + position.z * 0.7f;
    const f32 yaw = time * 1.5f + phase;
    const vec3 base = position + vec3(0.0f, 0.2f + 0.05f * std::sin(time * 2.5f + phase), 0.0f);
    const u32 copies = count >= 16 ? 3u : count >= 2 ? 2u : 1u; // a stack looks like a small pile
    for (u32 k = 0; k < copies; ++k) {
        const vec3 at = base + vec3(0.08f * static_cast<f32>(k), 0.06f * static_cast<f32>(k), -0.05f * static_cast<f32>(k));
        if (d.block != world::kInvalidBlock && d.block < registry.size()) {
            appendBlockCube(out, registry, d.block, at, 0.25f, yaw, ~0u);
            continue;
        }
        const i32 layer = itemTextureLayer(registry, d.name);
        for (u32 cross = 0; cross < 2; ++cross) {
            const f32 a = yaw + static_cast<f32>(cross) * 1.5707963f;
            const vec3 r(std::cos(a) * 0.15f, 0.0f, std::sin(a) * 0.15f), up(0.0f, 0.15f, 0.0f);
            // Both sides, so the sprite shows from every angle.
            for (u32 side = 0; side < 2; ++side) {
                const vec3 rr = side == 0 ? r : -r;
                render::WorldQuad q;
                q.pos = {at - rr + up, at - rr - up, at + rr - up, at + rr + up};
                q.uv = kFaceUv;
                if (layer >= 0) {
                    q.texture = render::UiTexture::Block;
                    q.layer = static_cast<u32>(layer);
                } else {
                    q.texture = render::UiTexture::Solid;
                    q.color = 0xFF3A8AC8u; // warm amber tile until the item has art
                }
                out.push_back(q);
            }
        }
    }
}

void appendCracks(std::vector<render::WorldQuad>& out, ivec3 voxel, f32 progress, u32 viewMask) {
    if (progress <= 0.0f)
        return;
    static constexpr char kStages[] = {'.', ':', '+', '%', '#'};
    const auto stage = static_cast<usize>(std::clamp(progress, 0.0f, 0.999f) * 5.0f);
    const vec4 g = render::fontGlyphUv(kStages[stage]);
    const vec3 centre = vec3(voxel) + vec3(0.5f);
    for (const FaceCorners& f : kFaces) {
        render::WorldQuad q;
        for (u32 i = 0; i < 4; ++i) {
            // Just outside the face so it wins the depth test against it.
            q.pos[i] = centre + f.c[i] * 1.004f;
            q.uv[i] = vec2(kFaceUv[i].x == 0 ? g.x : g.z, kFaceUv[i].y == 0 ? g.y : g.w);
        }
        q.texture = render::UiTexture::Font;
        q.color = 0xFF1A2A3Au; // dark brown cracks
        q.viewMask = viewMask;
        out.push_back(q);
    }
}

} // namespace dc::client
