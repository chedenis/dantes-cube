// WS0 stub: ticks, players and chunk-radius maths work; movement, edits and
// chunk streaming are TODO(WS8).

#include "dc/sim/sim.hpp"

#include <algorithm>

#include "dc/core/profile.hpp"

namespace dc::sim {

struct Sim::Impl {
    Impl(const world::BlockRegistry& r, const SimConfig& c) : world(r), generator(r, c.seed) {}
    world::World world;
    worldgen::Generator generator;
    std::vector<PlayerInfo> players;
    net::Tick tick = 0;
    net::PlayerId nextPlayer = 1;
    net::EntityId nextEntity = 1;
};

Sim::Sim(const world::BlockRegistry& registry, const SimConfig& config)
    : m_config(config), m_impl(std::make_unique<Impl>(registry, config)) {}
Sim::~Sim() = default;

net::PlayerId Sim::addPlayer(std::string_view name) {
    PlayerInfo p;
    p.id = m_impl->nextPlayer++;
    p.entity = m_impl->nextEntity++;
    p.name = std::string(name);
    p.move.position = vec3(0.5f, static_cast<f32>(m_impl->generator.surfaceHeight(0, 0) + 1), 0.5f);
    m_impl->players.push_back(std::move(p));
    return m_impl->players.back().id;
}

void Sim::removePlayer(net::PlayerId id) {
    std::erase_if(m_impl->players, [&](const PlayerInfo& p) { return p.id == id; });
}

const PlayerInfo* Sim::player(net::PlayerId id) const {
    for (const PlayerInfo& p : m_impl->players)
        if (p.id == id)
            return &p;
    return nullptr;
}

std::span<const PlayerInfo> Sim::players() const { return m_impl->players; }

TickResult Sim::tick(std::span<const net::PlayerCommand> commands) {
    DC_PROFILE_ZONE();
    TickResult r;
    for (const net::PlayerCommand& c : commands) {
        for (PlayerInfo& p : m_impl->players) {
            if (p.id == c.player && c.sequence > p.lastSequence) {
                p.lastSequence = c.sequence;
                p.move.crouching = c.move.crouch;
                p.pitch = c.pitch;
                // TODO(WS8): stepMovement, edit validation (reach, overlap, permissions).
            }
        }
    }
    r.tick = ++m_impl->tick;
    for (const PlayerInfo& p : m_impl->players) {
        net::EntityState e;
        e.id = p.entity;
        e.kind = net::EntityKind::Player;
        e.owner = p.id;
        e.position = p.move.position;
        e.velocity = p.move.velocity;
        e.yaw = 0.0f;
        e.pitch = p.pitch;
        e.onGround = p.move.onGround;
        e.crouching = p.move.crouching;
        r.entities.push_back(e);
        r.acks.push_back({p.id, p.lastSequence, p.move});
    }
    return r;
}

std::vector<world::ChunkCoord> Sim::chunksNear(net::PlayerId id) const {
    const PlayerInfo* p = player(id);
    if (!p)
        return {};
    return chunksInRadius(world::chunkOf(world::voxelAt(p->move.position)), m_config.viewRadiusChunks);
}

const world::World& Sim::world() const { return m_impl->world; }
const worldgen::Generator& Sim::generator() const { return m_impl->generator; }
net::Tick Sim::currentTick() const { return m_impl->tick; }

bool Sim::save() {
    return m_config.saveDir.empty(); // TODO(WS8/WS2): RegionStore
}

std::vector<world::ChunkCoord> chunksInRadius(world::ChunkCoord centre, i32 radius) {
    std::vector<world::ChunkCoord> out;
    if (radius < 0)
        return out;
    const i32 r2 = radius * radius;
    for (i32 y = -radius; y <= radius; ++y)
        for (i32 z = -radius; z <= radius; ++z)
            for (i32 x = -radius; x <= radius; ++x)
                if (x * x + y * y + z * z <= r2)
                    out.emplace_back(centre.v + ivec3(x, y, z));
    std::stable_sort(out.begin(), out.end(), [&](const world::ChunkCoord& a, const world::ChunkCoord& b) {
        auto dist2 = [&](const world::ChunkCoord& c) {
            const ivec3 d = c.v - centre.v;
            return d.x * d.x + d.y * d.y + d.z * d.z;
        };
        return dist2(a) < dist2(b);
    });
    return out;
}

} // namespace dc::sim
