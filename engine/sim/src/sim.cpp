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
#include "dc/world/region.hpp"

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
    // Chunks changed by players since they were last written. Without a save
    // directory they stay loaded for the whole session so edits are never lost.
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> editedChunks;
    std::unique_ptr<world::RegionStore> store; // null when SimConfig::saveDir is empty
    std::vector<net::PlayerCommand> sorted; // scratch
    std::vector<world::ChunkCoord> dirty;   // scratch
    std::vector<net::PlayerId> inventoryDirty; // to replicate after this tick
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

    bool applyEdit(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out);
    bool applyInventory(PlayerInfo& p, const net::InventoryRequest& req);
    bool stationNear(const PlayerInfo& p, world::BlockId station) const;
    void markInventory(net::PlayerId id) {
        if (std::find(inventoryDirty.begin(), inventoryDirty.end(), id) == inventoryDirty.end())
            inventoryDirty.push_back(id);
    }
    const SimConfig* config = nullptr;
    void streamChunks(i32 radius);
    void unloadFarChunks(i32 radius);
};

static vec3 eyeOf(const PlayerInfo& p) {
    const world::PlayerShape shape;
    const f32 eyeHeight =
        p.move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    return p.move.position + vec3(0.0f, eyeHeight, 0.0f);
}

bool Sim::Impl::stationNear(const PlayerInfo& p, world::BlockId station) const {
    const items::Content& content = *config->content;
    const vec3 eye = eyeOf(p);
    const f32 reach = config->stationReach;
    const ivec3 lo = world::voxelAt(eye - vec3(reach));
    const ivec3 hi = world::voxelAt(eye + vec3(reach));
    for (i32 y = lo.y; y <= hi.y; ++y)
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x) {
                const ivec3 v(x, y, z);
                if (!world.hasChunk(world::chunkOf(v)) || content.familyOf(world.getBlock(v)) != station)
                    continue;
                const vec3 closest = glm::clamp(eye, vec3(v), vec3(v) + vec3(1.0f));
                if (glm::distance(eye, closest) <= reach)
                    return true;
            }
    return false;
}

bool Sim::Impl::applyInventory(PlayerInfo& p, const net::InventoryRequest& req) {
    if (!config->content)
        return false;
    const items::Content& content = *config->content;
    switch (req.op) {
    case net::InventoryOp::None:
        return false;
    case net::InventoryOp::MoveSlot:
        return p.inventory.move(content.items, req.from, req.to);
    case net::InventoryOp::Craft: {
        if (req.recipe >= content.recipes.size())
            return false;
        const items::Recipe& recipe = content.recipes.get(req.recipe);
        if (recipe.stationBlock != world::kInvalidBlock && !stationNear(p, recipe.stationBlock))
            return false;
        u32 made = 0;
        const u32 times = std::clamp<u32>(req.times, 1, 64);
        while (made < times && p.inventory.craft(content.items, recipe))
            ++made;
        return made > 0;
    }
    }
    return false;
}

bool Sim::Impl::applyEdit(PlayerInfo& p, const net::EditRequest& e, net::BlockEdit& out) {
    const f32 maxReach = config->maxReach;
    const items::Content* content = config->content.get();
    const vec3 eye = eyeOf(p);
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
        if (content) {
            // The block goes straight into the breaker's inventory; with no room it is lost.
            const items::ItemStack drop = content->dropFor(targetBlock);
            if (!drop.empty() && p.inventory.add(content->items, drop) != drop.count)
                markInventory(p.id);
        }
    } else if (e.kind == net::EditKind::Place) {
        if (!isAxisNormal(e.normal) || targetBlock == world::kAir)
            return false;
        if (e.block == world::kAir || e.block >= registry.size())
            return false;
        if (content) {
            // Survival: the block must come from the selected hotbar slot.
            const items::ItemStack& held = p.inventory.slot(p.selectedSlot);
            if (held.empty() || content->items.info(held.item).block != content->familyOf(e.block))
                return false;
        }
        const ivec3 at = e.target + e.normal;
        if (!world.hasChunk(world::chunkOf(at)) || world.getBlock(at) != world::kAir)
            return false;
        if (registry.isSolid(e.block))
            for (const PlayerInfo& other : players)
                if (world::overlapsVoxel(world::playerBounds(other.move), at))
                    return false;
        world.setBlock(at, e.block);
        out = {at, e.block, p.id};
        if (content) {
            p.inventory.takeOne(p.selectedSlot);
            markInventory(p.id);
        }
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
                // Saved chunks (edited in an earlier session) win over generation.
                std::optional<world::ChunkData> saved = store ? store->loadChunk(list[at]) : std::nullopt;
                world.insertChunk(list[at], saved ? std::move(*saved) : generator.generate(list[at]));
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
        if (!store && editedChunks.contains(c))
            return; // nowhere to write it: keep it
        for (const PlayerInfo& p : players) {
            const ivec3 d = c.v - world::chunkOf(world::voxelAt(p.move.position)).v;
            if (d.x * d.x + d.y * d.y + d.z * d.z <= keep2)
                return;
        }
        drop.push_back(c);
    });
    for (const world::ChunkCoord& c : drop) {
        std::optional<world::ChunkData> data = world.removeChunk(c);
        if (store && data && editedChunks.erase(c) > 0)
            store->saveChunk(c, *data);
    }
}

Sim::Sim(const world::BlockRegistry& registry, const SimConfig& config) : m_config(config) {
    std::unique_ptr<world::RegionStore> store;
    net::Tick tick = 0;
    if (!m_config.saveDir.empty()) {
        store = world::RegionStore::open(m_config.saveDir);
        if (!store) {
            DC_LOG_ERROR("sim: cannot open save directory {}; this session will not be saved",
                         m_config.saveDir.string());
        } else if (std::optional<world::WorldMeta> meta = store->loadMeta()) {
            // An existing world keeps its own seed, whatever the config asked for.
            m_config.seed.value = meta->seed;
            tick = static_cast<net::Tick>(meta->gameTick);
            DC_LOG_INFO("sim: loaded world {} (seed {:#x}, tick {})", m_config.saveDir.string(), meta->seed, tick);
        } else {
            DC_LOG_INFO("sim: new world {} (seed {:#x})", m_config.saveDir.string(), m_config.seed.value);
        }
    }
    m_impl = std::make_unique<Impl>(registry, m_config);
    m_impl->config = &m_config;
    for (const auto& pass : m_config.featurePasses)
        m_impl->generator.addFeaturePass(pass);
    m_impl->store = std::move(store);
    m_impl->tick = tick;
    if (m_impl->store)
        save(); // write the metadata now so the folder is a valid world from the start
}
Sim::~Sim() = default;

net::PlayerId Sim::addPlayer(std::string_view name) {
    PlayerInfo p;
    p.id = m_impl->nextPlayer++;
    p.entity = m_impl->nextEntity++;
    p.name = std::string(name);
    p.move.position = vec3(0.5f, static_cast<f32>(m_impl->generator.surfaceHeight(0, 0) + 1), 0.5f);
    m_impl->players.push_back(std::move(p));
    const net::PlayerId id = m_impl->players.back().id;
    if (m_config.content)
        m_impl->markInventory(id); // the owner gets its (empty) inventory with the first update
    return id;
}

void Sim::removePlayer(net::PlayerId id) {
    if (PlayerInfo* p = m_impl->findPlayer(id))
        m_impl->pendingDespawn.push_back(p->entity);
    std::erase_if(m_impl->players, [&](const PlayerInfo& p) { return p.id == id; });
    m_impl->yaw.erase(id);
    m_impl->near.erase(id);
    std::erase(m_impl->inventoryDirty, id);
}

u32 Sim::give(net::PlayerId id, items::ItemStack stack) {
    PlayerInfo* p = m_impl->findPlayer(id);
    if (!p || !m_config.content)
        return stack.count;
    const u32 left = p->inventory.add(m_config.content->items, stack);
    if (left != stack.count)
        m_impl->markInventory(id);
    return left;
}

net::InventorySnapshot snapshotOf(net::PlayerId player, const items::Inventory& inventory) {
    net::InventorySnapshot s;
    s.player = player;
    s.slots.reserve(items::kInventorySlots);
    for (const items::ItemStack& st : inventory.slots())
        s.slots.push_back({st.item, st.count, st.instance});
    return s;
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
        p->selectedSlot = static_cast<u8>(std::min<u32>(c.selectedSlot, items::kHotbarSlots - 1));
        if (c.inventory.op != net::InventoryOp::None && s.applyInventory(*p, c.inventory))
            s.markInventory(p->id);
        net::BlockEdit edit;
        if (c.edit.kind != net::EditKind::None && s.applyEdit(*p, c.edit, edit))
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
    for (net::PlayerId id : s.inventoryDirty)
        if (const PlayerInfo* p = s.findPlayer(id))
            r.inventories.push_back(snapshotOf(id, p->inventory));
    s.inventoryDirty.clear();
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
    Impl& s = *m_impl;
    if (!s.store)
        return m_config.saveDir.empty(); // nothing to save to is only an error if saving was asked for
    DC_PROFILE_ZONE();
    bool ok = true;
    usize written = 0;
    for (const world::ChunkCoord& c : s.editedChunks)
        if (const world::ChunkData* data = s.world.findChunk(c)) {
            ok &= s.store->saveChunk(c, *data);
            ++written;
        }
    world::WorldMeta meta;
    meta.seed = m_config.seed.value;
    meta.gameTick = s.tick;
    ok &= s.store->saveMeta(meta);
    ok &= s.store->flush();
    if (ok)
        s.editedChunks.clear();
    else
        DC_LOG_ERROR("sim: saving {} failed", m_config.saveDir.string());
    DC_LOG_INFO("sim: saved {} chunk(s) to {}", written, m_config.saveDir.string());
    return ok;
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
