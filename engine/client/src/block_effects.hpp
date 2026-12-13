#pragma once
// Block breaking effects, all client side and purely visual:
//
//  * cracks drawn over a block while it is being mined (ten stages that grow
//    from the middle of each face outward),
//  * a burst of chips when a block breaks, each chip a small piece cut from
//    the broken block's own textures, so any texture set (the repo's 32px art,
//    the painted set, a local pack) gets matching debris for free,
//  * light dust puffing off the face being dug.
//
// Chips fall, land on solid voxels and shrink away. Every quad is a
// render::WorldQuad (the renderer's world quad pass, see dc/render/ui.hpp);
// chips and dust are billboards built per view, so split screen works.
//
// A break also raises a BreakEvent for whoever listens (a break sound later).
#include <functional>
#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/render/ui.hpp"
#include "dc/world/block.hpp"

namespace dc::world {
class World;
}

namespace dc::client {

// Cracks over every face of `voxel` for mining `progress` 0..1 (ten stages;
// nothing at 0). The pattern is fixed per voxel and face, so it grows
// steadily instead of flickering. `viewMask` as in render::WorldQuad.
void appendCracks(std::vector<render::WorldQuad>& out, ivec3 voxel, f32 progress, u32 viewMask);
inline constexpr u32 kCrackStages = 10;

// A block that disappeared from the world, for sounds and other listeners.
struct BreakEvent {
    ivec3 voxel{0};
    world::BlockId block = world::kAir; // what was there
    bool local = false;                 // broken by a player on this machine
};

// Whether a change from `before` should look like a break: anything but air
// and plain fluid (water and lava flowing in or out are not breaks).
bool looksLikeBreak(const world::BlockRegistry& registry, world::BlockId before);

// A camera to face billboards toward.
struct EffectView {
    vec3 position{0.0f};
    vec3 right{1.0f, 0.0f, 0.0f};
    vec3 up{0.0f, 1.0f, 0.0f};
    u32 viewMask = ~0u;
};
// Camera axes from a view matrix (world -> view).
EffectView effectView(const mat4& viewMatrix, vec3 position, u32 viewMask);

struct Particle {
    vec3 position{0.0f};
    vec3 velocity{0.0f};
    f32 age = 0.0f;
    f32 life = 1.0f;
    f32 size = 0.1f;      // edge in metres at full size
    f32 gravity = 18.0f;  // m/s^2 downward
    vec2 uv0{0.0f};       // corner of the texture piece
    f32 uvSize = 0.25f;   // edge of the texture piece in face uv
    u32 layer = 0;        // block texture layer
    bool resting = false; // landed
};

class BlockEffects {
public:
    static constexpr u32 kMaxParticles = 640;    // oldest are replaced past this
    static constexpr u32 kChipsPerBreak = 36;
    static constexpr f32 kDrawDistance = 48.0f;  // metres from a camera

    explicit BlockEffects(u32 seed = 0x5eedu);

    // A block broke at `voxel`: burst of chips, then the listener.
    void blockBroken(const world::BlockRegistry& registry, ivec3 voxel, world::BlockId block, bool local);
    // `count` dust specks off face `normal` of `voxel` (a block being dug).
    void dust(const world::BlockRegistry& registry, ivec3 voxel, ivec3 normal, world::BlockId block, u32 count);

    // Moves, lands and ages every particle. Solid voxels of `world` stop them.
    void update(f32 dt, const world::World& world);

    // One camera-facing quad per particle and view within kDrawDistance.
    void appendQuads(std::vector<render::WorldQuad>& out, std::span<const EffectView> views) const;

    void setBreakListener(std::function<void(const BreakEvent&)> listener) { m_listener = std::move(listener); }

    std::span<const Particle> particles() const { return m_particles; }
    void clear() { m_particles.clear(); }

private:
    f32 random01();
    f32 random(f32 lo, f32 hi) { return lo + (hi - lo) * random01(); }
    void add(const Particle& p);
    u32 pieceLayer(const world::BlockRegistry& registry, world::BlockId block);

    std::vector<Particle> m_particles;
    u32 m_next = 0; // ring position once full
    u32 m_rng;
    std::function<void(const BreakEvent&)> m_listener;
};

} // namespace dc::client
