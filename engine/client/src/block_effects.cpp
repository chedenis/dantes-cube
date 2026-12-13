#include "block_effects.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include <glm/geometric.hpp>

#include "dc/core/profile.hpp"
#include "dc/world/world.hpp"

namespace dc::client {
namespace {

using world::Face;

// Unit cube corners per face, counter-clockwise seen from outside, starting at
// the face's top-left (uv 0,0): top-left, bottom-left, bottom-right, top-right.
// Same table as item_quads.cpp, so cracks line up with the block's texture.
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

constexpr u32 kCrackColor = 0xFF14181Cu; // near-black, a little warm, RGBA8 with R in the low byte
constexpr f32 kCrackLift = 1.006f;        // just outside the face so it wins the depth test
constexpr f32 kTwoPi = 6.2831853f;

u32 hash3(ivec3 v, u32 salt) {
    u32 h = 2166136261u ^ salt;
    for (i32 c : {v.x, v.y, v.z}) {
        h ^= static_cast<u32>(c);
        h *= 16777619u;
        h ^= h >> 15;
    }
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return h == 0 ? 1u : h;
}

u32 xorshift(u32& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

f32 unit(u32& s) { return static_cast<f32>(xorshift(s) >> 8) * (1.0f / 16777216.0f); }
f32 range(u32& s, f32 lo, f32 hi) { return lo + (hi - lo) * unit(s); }

// One crack segment in face uv (0..1), shown from `stage` on.
struct CrackSeg {
    vec2 a, b;
    f32 width;
    u32 stage;
};
constexpr u32 kMaxCrackSegs = 128;

bool insideFace(vec2 p) { return p.x > 0.03f && p.x < 0.97f && p.y > 0.03f && p.y < 0.97f; }

// A few cracks running out from near the middle of the face, wobbling, with
// side branches. Stage = steps from the middle, so the crack grows outward.
u32 crackPattern(u32 seed, std::array<CrackSeg, kMaxCrackSegs>& out) {
    u32 n = 0;
    u32 s = seed;
    const vec2 centre(0.5f + range(s, -0.1f, 0.1f), 0.5f + range(s, -0.1f, 0.1f));
    const u32 rays = 4u + (xorshift(s) & 1u);
    const f32 a0 = range(s, 0.0f, kTwoPi);
    for (u32 r = 0; r < rays; ++r) {
        f32 angle = a0 + kTwoPi * static_cast<f32>(r) / static_cast<f32>(rays) + range(s, -0.4f, 0.4f);
        vec2 p = centre;
        for (u32 step = 0; step < kCrackStages && n < kMaxCrackSegs; ++step) {
            angle += range(s, -0.45f, 0.45f);
            const vec2 q = p + range(s, 0.06f, 0.09f) * vec2(std::cos(angle), std::sin(angle));
            if (!insideFace(q))
                break;
            const f32 width = 0.05f - 0.0035f * static_cast<f32>(step);
            out[n++] = {p, q, width, step};
            if (step >= 1 && step + 1 < kCrackStages && unit(s) < 0.4f) {
                f32 bang = angle + (unit(s) < 0.5f ? -1.0f : 1.0f) * range(s, 0.6f, 1.1f);
                vec2 bp = q;
                for (u32 t = 0; t < 4 && n < kMaxCrackSegs; ++t) {
                    bang += range(s, -0.4f, 0.4f);
                    const vec2 bq = bp + range(s, 0.04f, 0.06f) * vec2(std::cos(bang), std::sin(bang));
                    if (!insideFace(bq))
                        break;
                    out[n++] = {bp, bq, width * 0.6f, std::min(step + 1 + t, kCrackStages - 1)};
                    bp = bq;
                }
            }
            p = q;
        }
    }
    return n;
}

} // namespace

void appendCracks(std::vector<render::WorldQuad>& out, ivec3 voxel, f32 progress, u32 viewMask) {
    if (!(progress > 0.0f))
        return;
    const u32 shown = std::min(static_cast<u32>(progress * static_cast<f32>(kCrackStages)), kCrackStages - 1) + 1;
    const vec3 centre = vec3(voxel) + vec3(0.5f);
    std::array<CrackSeg, kMaxCrackSegs> segs;
    for (const FaceCorners& f : kFaces) {
        const u32 n = crackPattern(hash3(voxel, static_cast<u32>(f.face)), segs);
        const vec3 o = f.c[0], du = f.c[3] - f.c[0], dv = f.c[1] - f.c[0];
        for (u32 i = 0; i < n; ++i) {
            const CrackSeg& g = segs[i];
            if (g.stage >= shown)
                continue;
            const vec2 d = glm::normalize(g.b - g.a) * (g.width * 0.5f);
            const vec2 side(-d.y, d.x);
            std::array<vec2, 4> uv = {g.a - d + side, g.a - d - side, g.b + d - side, g.b + d + side};
            // Same winding as the face's own corners (top-left, bottom-left, bottom-right).
            const vec2 e1 = uv[1] - uv[0], e2 = uv[2] - uv[0];
            if (e1.x * e2.y - e1.y * e2.x > 0.0f)
                std::swap(uv[1], uv[3]);
            render::WorldQuad q;
            for (u32 k = 0; k < 4; ++k) {
                q.pos[k] = centre + (o + uv[k].x * du + uv[k].y * dv) * kCrackLift;
                q.uv[k] = uv[k];
            }
            q.texture = render::UiTexture::Solid;
            q.color = kCrackColor;
            q.viewMask = viewMask;
            out.push_back(q);
        }
    }
}

bool looksLikeBreak(const world::BlockRegistry& registry, world::BlockId before) {
    if (before == world::kAir || before >= registry.size())
        return false;
    const world::BlockInfo& info = registry.info(before);
    const bool plainFluid = info.fluid != world::Fluid::None && info.shape == world::BlockShape::Cube && !info.solid;
    return !plainFluid;
}

EffectView effectView(const mat4& viewMatrix, vec3 position, u32 viewMask) {
    EffectView v;
    v.position = position;
    v.right = vec3(viewMatrix[0][0], viewMatrix[1][0], viewMatrix[2][0]);
    v.up = vec3(viewMatrix[0][1], viewMatrix[1][1], viewMatrix[2][1]);
    v.viewMask = viewMask;
    return v;
}

BlockEffects::BlockEffects(u32 seed) : m_rng(seed == 0 ? 1u : seed) { m_particles.reserve(kMaxParticles); }

f32 BlockEffects::random01() { return unit(m_rng); }

void BlockEffects::add(const Particle& p) {
    if (m_particles.size() < kMaxParticles) {
        m_particles.push_back(p);
        return;
    }
    m_particles[m_next] = p;
    m_next = (m_next + 1) % kMaxParticles;
}

u32 BlockEffects::pieceLayer(const world::BlockRegistry& registry, world::BlockId block) {
    const auto face = static_cast<Face>(std::min<u32>(static_cast<u32>(random01() * 6.0f), 5u));
    return registry.texture(block, face);
}

void BlockEffects::blockBroken(const world::BlockRegistry& registry, ivec3 voxel, world::BlockId block, bool local) {
    if (block != world::kAir && block < registry.size()) {
        const vec3 centre = vec3(voxel) + vec3(0.5f);
        // Plants and other small blocks shed fewer, smaller chips.
        const bool small = registry.info(block).shape == world::BlockShape::Cross;
        const u32 chips = small ? kChipsPerBreak / 3 : kChipsPerBreak;
        for (u32 i = 0; i < chips; ++i) {
            Particle p;
            const vec3 offset(random(-0.4f, 0.4f), random(-0.4f, 0.4f), random(-0.4f, 0.4f));
            p.position = centre + offset;
            // Out from the middle, with a small hop.
            p.velocity = offset * random(2.5f, 5.0f) + vec3(0.0f, random(1.0f, 2.8f), 0.0f);
            p.life = random(0.7f, 1.5f);
            p.size = small ? random(0.05f, 0.09f) : random(0.08f, 0.15f);
            p.gravity = 18.0f;
            p.uvSize = 0.25f;
            p.uv0 = vec2(random(0.0f, 0.75f), random(0.0f, 0.75f));
            p.layer = pieceLayer(registry, block);
            add(p);
        }
    }
    if (m_listener)
        m_listener(BreakEvent{voxel, block, local});
}

void BlockEffects::dust(const world::BlockRegistry& registry, ivec3 voxel, ivec3 normal, world::BlockId block,
                        u32 count) {
    if (block == world::kAir || block >= registry.size())
        return;
    const vec3 n(normal);
    // Two directions across the face.
    const vec3 t1 = std::abs(n.y) > 0.5f ? vec3(1.0f, 0.0f, 0.0f) : vec3(0.0f, 1.0f, 0.0f);
    const vec3 t2 = glm::cross(n, t1);
    const vec3 faceCentre = vec3(voxel) + vec3(0.5f) + n * 0.52f;
    for (u32 i = 0; i < count; ++i) {
        Particle p;
        p.position = faceCentre + t1 * random(-0.35f, 0.35f) + t2 * random(-0.35f, 0.35f);
        p.velocity = n * random(0.5f, 1.3f) + t1 * random(-0.4f, 0.4f) + t2 * random(-0.4f, 0.4f) +
                     vec3(0.0f, random(0.2f, 0.7f), 0.0f);
        p.life = random(0.3f, 0.55f);
        p.size = random(0.04f, 0.07f);
        p.gravity = 5.0f; // drifts rather than drops
        p.uvSize = 0.125f;
        p.uv0 = vec2(random(0.0f, 0.875f), random(0.0f, 0.875f));
        p.layer = pieceLayer(registry, block);
        add(p);
    }
}

void BlockEffects::update(f32 dt, const world::World& world) {
    DC_PROFILE_ZONE();
    if (dt <= 0.0f)
        return;
    const world::BlockRegistry& reg = world.registry();
    const auto solidAt = [&](vec3 p) {
        const world::BlockId id = world.getBlock(ivec3(glm::floor(p)));
        return id < reg.size() && reg.isSolid(id);
    };
    for (usize i = 0; i < m_particles.size();) {
        Particle& p = m_particles[i];
        p.age += dt;
        if (p.age >= p.life) {
            p = m_particles.back();
            m_particles.pop_back();
            if (m_next >= m_particles.size())
                m_next = 0;
            continue;
        }
        if (!p.resting) {
            p.velocity.y -= p.gravity * dt;
            p.velocity *= std::max(0.0f, 1.0f - 0.8f * dt); // a little air drag
            const vec3 next = p.position + p.velocity * dt;
            if (solidAt(next) && !solidAt(p.position)) {
                if (p.velocity.y < 0.0f && solidAt(vec3(p.position.x, next.y, p.position.z))) {
                    // Fell onto the top of a solid voxel: settle on it.
                    p.position.y = std::floor(next.y) + 1.0f + p.size * 0.25f;
                    p.velocity = vec3(0.0f);
                    p.resting = true;
                } else {
                    // Hit a wall or ceiling: lose most of the speed and bounce off.
                    p.velocity = vec3(-p.velocity.x * 0.3f, std::min(p.velocity.y, 0.0f), -p.velocity.z * 0.3f);
                }
            } else {
                p.position = next;
            }
        }
        ++i;
    }
}

void BlockEffects::appendQuads(std::vector<render::WorldQuad>& out, std::span<const EffectView> views) const {
    DC_PROFILE_ZONE();
    constexpr f32 kDraw2 = kDrawDistance * kDrawDistance;
    for (const Particle& p : m_particles) {
        // Shrink away over the last third of the life.
        const f32 fade = std::clamp((p.life - p.age) / (0.35f * p.life), 0.0f, 1.0f);
        const f32 h = 0.5f * p.size * fade;
        if (h < 0.002f)
            continue;
        const vec2 u0 = p.uv0, u1 = p.uv0 + vec2(p.uvSize);
        for (const EffectView& v : views) {
            const vec3 rel = p.position - v.position;
            if (glm::dot(rel, rel) > kDraw2)
                continue;
            const vec3 r = v.right * h, u = v.up * h;
            render::WorldQuad q;
            // Top-left, bottom-left, bottom-right, top-right as the camera sees it:
            // counter-clockwise toward the camera, like a block face.
            q.pos = {p.position - r + u, p.position - r - u, p.position + r - u, p.position + r + u};
            q.uv = {vec2(u0.x, u0.y), vec2(u0.x, u1.y), vec2(u1.x, u1.y), vec2(u1.x, u0.y)};
            q.texture = render::UiTexture::Block;
            q.layer = p.layer;
            q.viewMask = v.viewMask;
            out.push_back(q);
        }
    }
}

} // namespace dc::client
