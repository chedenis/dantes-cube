#include "sign_quads.hpp"

#include "dc/core/profile.hpp"

namespace dc::client {

namespace {
constexpr f32 kGlyph = 0.9f / static_cast<f32>(world::kSignLineChars); // metres per character
constexpr f32 kLineStep = 0.1f;
} // namespace

u32 appendSignText(std::vector<render::WorldQuad>& out, const world::BlockInfo& info, ivec3 voxel,
                   const world::SignLines& lines, u32 viewMask) {
    const world::SignFace face = world::signFace(info);
    if (face.size.x <= 0.0f)
        return 0;
    const vec3 centre = vec3(voxel) + face.centre;
    const vec3 r = face.right * (kGlyph * 0.5f), u = face.up * (kGlyph * 0.5f);
    u32 glyphs = 0;
    for (u32 li = 0; li < world::kSignLines; ++li) {
        const std::string& line = lines[li];
        if (line.empty())
            continue;
        const f32 y = (1.5f - static_cast<f32>(li)) * kLineStep; // four lines around the centre
        const f32 x0 = -0.5f * kGlyph * static_cast<f32>(line.size()) + 0.5f * kGlyph;
        for (usize ci = 0; ci < line.size() && ci < world::kSignLineChars; ++ci) {
            if (line[ci] == ' ')
                continue;
            const vec3 c = centre + face.right * (x0 + kGlyph * static_cast<f32>(ci)) + face.up * y;
            const vec4 uv = render::fontGlyphUv(line[ci]);
            render::WorldQuad q;
            // Counter-clockwise seen from the front: top left, bottom left, bottom right, top right.
            q.pos = {c - r + u, c - r - u, c + r - u, c + r + u};
            q.uv = {vec2(uv.x, uv.y), vec2(uv.x, uv.w), vec2(uv.z, uv.w), vec2(uv.z, uv.y)};
            q.color = kSignInk;
            q.texture = render::UiTexture::Font;
            q.viewMask = viewMask;
            out.push_back(q);
            ++glyphs;
        }
    }
    return glyphs;
}

void appendSignTexts(std::vector<render::WorldQuad>& out, const world::World& world, const world::SignStore& signs,
                     std::span<const vec3> eyes) {
    DC_PROFILE_ZONE();
    if (signs.size() == 0 || eyes.empty())
        return;
    const world::BlockRegistry& reg = world.registry();
    constexpr f32 kFar2 = kSignTextDistance * kSignTextDistance;
    signs.forEach([&](const world::SignText& s) {
        u32 mask = 0;
        const vec3 mid = vec3(s.voxel) + vec3(0.5f);
        for (usize i = 0; i < eyes.size() && i < 32; ++i) {
            const vec3 d = mid - eyes[i];
            if (glm::dot(d, d) <= kFar2)
                mask |= 1u << i;
        }
        if (mask == 0)
            return;
        const world::BlockId id = world.getBlock(s.voxel);
        if (id >= reg.size() || !world::isSign(reg.info(id)))
            return;
        appendSignText(out, reg.info(id), s.voxel, s.lines, mask);
    });
}

} // namespace dc::client
