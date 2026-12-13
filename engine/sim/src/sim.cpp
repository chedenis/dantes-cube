// The authoritative simulation (WS8).
//
// Each tick: apply player commands in sequence order (one movement step per
// command, the same stepMovement() clients predict with), validate and apply
// block edits, then stream chunks in around players and out when no player is
// near. The sim never trusts a client: positions come only from its own
// movement step and every edit is checked for reach, support and overlap.

#include "dc/sim/sim.hpp"

#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/world/physics.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace dc::sim {
namespace {

constexpr u32 kMaxGeneratePerTick = 64;  // chunk generation budget per tick
constexpr u32 kUnloadIntervalTicks = 30; // how often far chunks are dropped
constexpr i32 kUnloadMarginChunks = 1;   // hysteresis beyond the view radius

struct NearCache {
    world::ChunkCoord centre;
    i32 radius = -1;
    std::vector<world::ChunkCoord> chunks;
};

bool isAxisNormal(ivec3 n) {
    const ivec3 a = glm::abs(n);
    return a.x <= 1 && a.y <= 1 && a.z <= 1 && a.x + a.y + a.z == 1;
}

} // namespace

struct Sim::Impl {
    Impl(const world::BlockRegistry& r, const SimConfig& c)
        : registry(r), world(r), generator(r, c.seed, c.generator) {}

    const world::BlockRegistry& registry;
    world::World world;
    worldgen::Generator generator;
    std::vector<PlayerInfo> players;
    std::unordered_map<net::PlayerId, f32> yaw;
    std::unordered_map<net::PlayerId, NearCache> near;
    std::vector<net::EntityId> pendingDespawn;
    // Chunks changed by players. Kept loaded until saving exists (TODO(WS8): RegionStore).
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> editedChunks;
    std::vector<net::PlayerCommand> sorted; // scratch
    std::vector<world::ChunkCoord> dirty;   // scratch
    net::Tick tick = 0;
    net::PlayerId nextPlayer = 1;
    net::EntityId nextEntity = 1;

    PlayerInfo* findPlayer(net::PlayerId id) {
        for (PlayerInfo& p : players)
            if (p.id == id)
                return &p;
        return nullptr;
    }

    const std::vector<world::ChunkCoord>& nearList(const PlayerInfo& p, i32 radius) {
        NearCache& c = near[p.id];
        const world::ChunkCoord centre = world::chunkOf(world::voxelAt(p.move.position));
        if (c.radius != radius || !(c.centre == centre)) {
            c.centre = centre;
            c.radius = radius;
            c.chunks = chunksInRadius(centre, radius);
        }
        return c.chunks;
    }

    // Unloaded chunks are solid to the sim, so nobody falls into ungenerated space.
    bool solid(ivec3 v) const {
        if (!world.hasChunk(world::chunkOf(v)))
            return true;
        return registry.isSolid(world.getBlock(v));
    }

    bool applyEdit(const PlayerInfo& p, const net::EditRequest& e, f32 maxReach, net::BlockEdit& out);
    void streamChunks(i32 radius);
    void unloadFarChunks(i32 radius);
};

bool Sim::Impl::applyEdit(const PlayerInfo& p, const net::EditRequest& e, f32 maxReach, net::BlockEdit& out) {
    const world::PlayerShape shape;
    const f32 eyeHeight =
        p.move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    const vec3 eye = p.move.position + vec3(0.0f, eyeHeight, 0.0f);
    const vec3 vmin(e.target);
    const vec3 closest = glm::clamp(eye, vmin, vmin + vec3(1.0f));
    if (glm::distance(eye, closest) > maxReach)
        return false;
    if (!world.hasChunk(world::chunkOf(e.target)))
        return false;
    const world::BlockId targetBlock = world.getBlock(e.target);

    if (e.kind == net::EditKind::Break) {
        if (targetBlock == world::kAir || registry.info(targetBlock).hardness < 0.0f)
            return false;
        world.setBlock(e.target, world::kAir);
        out = {e.target, world::kAir, p.id};
    } else if (e.kind == net::EditKind::Place) {
        if (!isAxisNormal(e.normal) || targetBlock == world::kAir)
            return false;
        if (e.block == world::kAir || e.block >= registry.size())
            return false;
        const ivec3 at = e.target + e.normal;
        if (!world.hasChunk(world::chunkOf(at)) || world.getBlock(at) != world::kAir)
            return false;
        if (registry.isSolid(e.block))
            for (const PlayerInfo& other : players)
                if (world::overlapsVoxel(world::playerBounds(other.move), at))
                    return false;
        world.setBlock(at, e.block);
        out = {at, e.block, p.id};
    } else {
        return false;
    }
    editedChunks.insert(world::chunkOf(out.voxel));
    return true;
}

void Sim::Impl::streamChunks(i32 radius) {
    // Round-robin over players, nearest chunks first, within the budget.
    u32 budget = kMaxGeneratePerTick;
    std::vector<usize> cursor(players.size(), 0);
    bool progress = true;
    while (budget > 0 && progress) {
        progress = false;
        for (usize i = 0; i < players.size() && budget > 0; ++i) {
            const std::vector<world::ChunkCoord>& list = nearList(players[i], radius);
            usize& at = cursor[i];
            while (at < list.size() && world.hasChunk(list[at]))
                ++at;
            if (at < list.size()) {
                world.insertChunk(list[at], generator.generate(list[at]));
                --budget;
                ++at;
                progress = true;
            }
        }
    }
}

void Sim::Impl::unloadFarChunks(i32 radius) {
    const i32 keep = radius + kUnloadMarginChunks;
    const i32 keep2 = keep * keep;
    std::vector<world::ChunkCoord> drop;
    world.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
        if (editedChunks.contains(c))
            return;
        for (const PlayerInfo& p : players) {
            const ivec3 d = c.v - world::chunkOf(world::voxelAt(p.move.position)).v;
            if (d.x * d.x + d.y * d.y + d.z * d.z <= keep2)
                return;
        }
        drop.push_back(c);
    });
    for (const world::ChunkCoord& c : drop)
        world.removeChunk(c);
}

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
    if (PlayerInfo* p = m_impl->findPlayer(id))
        m_impl->pendingDespawn.push_back(p->entity);
    std::erase_if(m_impl->players, [&](const PlayerInfo& p) { return p.id == id; });
    m_impl->yaw.erase(id);
    m_impl->near.erase(id);
}

const PlayerInfo* Sim::player(net::PlayerId id) const {
    return m_impl->findPlayer(id);
}

std::span<const PlayerInfo> Sim::players() const {
    return m_impl->players;
}

TickResult Sim::tick(std::span<const net::PlayerCommand> commands) {
    DC_PROFILE_ZONE();
    Impl& s = *m_impl;
    TickResult r;
    const f32 dt = tickSeconds();
    const auto solid = [&s](ivec3 v) { return s.solid(v); };

    // Commands in (player, sequence) order so a batch replays exactly as the client predicted it.
    s.sorted.assign(commands.begin(), commands.end());
    std::stable_sort(s.sorted.begin(), s.sorted.end(),
                     [](const net::PlayerCommand& a, const net::PlayerCommand& b) {
                         return a.player != b.player ? a.player < b.player : a.sequence < b.sequence;
                     });
    std::vector<net::PlayerId> commanded;
    for (const net::PlayerCommand& c : s.sorted) {
        PlayerInfo* p = s.findPlayer(c.player);
        if (!p)
            continue;
        if (commanded.empty() || commanded.back() != p->id)
            commanded.push_back(p->id);
        if (c.sequence <= p->lastSequence)
            continue;
        p->lastSequence = c.sequence;
        p->move = world::stepMovement(p->move, c.move, solid, dt);
        p->pitch = glm::clamp(c.pitch, -1.5707964f, 1.5707964f);
        s.yaw[p->id] = c.move.yaw;
        net::BlockEdit edit;
        if (c.edit.kind != net::EditKind::None && s.applyEdit(*p, c.edit, m_config.maxReach, edit))
            r.edits.push_back(edit);
    }

    r.tick = ++s.tick;
    s.streamChunks(m_config.viewRadiusChunks);
    if (s.tick % kUnloadIntervalTicks == 0)
        s.unloadFarChunks(m_config.viewRadiusChunks);
    s.world.drainDirty(s.dirty); // nothing consumes the server's dirty queue until saving lands
    s.dirty.clear();

    for (const PlayerInfo& p : s.players) {
        net::EntityState e;
        e.id = p.entity;
        e.kind = net::EntityKind::Player;
        e.owner = p.id;
        e.position = p.move.position;
        e.velocity = p.move.velocity;
        auto yaw = s.yaw.find(p.id);
        e.yaw = yaw == s.yaw.end() ? 0.0f : yaw->second;
        e.pitch = p.pitch;
        e.onGround = p.move.onGround;
        e.crouching = p.move.crouching;
        r.entities.push_back(e);
        if (std::find(commanded.begin(), commanded.end(), p.id) != commanded.end())
            r.acks.push_back({p.id, p.lastSequence, p.move});
    }
    r.despawned = std::move(s.pendingDespawn);
    s.pendingDespawn.clear();
    return r;
}

std::vector<world::ChunkCoord> Sim::chunksNear(net::PlayerId id) const {
    PlayerInfo* p = m_impl->findPlayer(id);
    if (!p)
        return {};
    return m_impl->nearList(*p, m_config.viewRadiusChunks);
}

const world::World& Sim::world() const {
    return m_impl->world;
}
const worldgen::Generator& Sim::generator() const {
    return m_impl->generator;
}
net::Tick Sim::currentTick() const {
    return m_impl->tick;
}

bool Sim::save() {
    if (m_config.saveDir.empty())
        return true;
    DC_LOG_WARN("sim: saving is not implemented yet; {} edited chunks not written",
                m_impl->editedChunks.size());
    return false; // TODO(WS8): write editedChunks through world::RegionStore once WS2 lands it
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
