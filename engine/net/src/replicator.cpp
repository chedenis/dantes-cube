// Per-connection replication (WS8).
//
// For every client the replicator remembers which chunks it holds and which
// entities it knows. Each tick it:
//   * sends snapshots of wanted chunks the client does not hold yet, nearest
//     first, within the per-update chunk count and byte caps;
//   * forwards this tick's block edits, but only for chunks the client already
//     held (a chunk sent in this same update is a snapshot taken after the
//     edits, so it already contains them); sign text the same way, with the
//     text of every sign in a newly sent chunk;
//   * unloads chunks that have not been wanted for kUnloadGraceTicks, so a
//     player pacing along a view-radius boundary does not re-download chunks;
//   * sends entities whose chunk is wanted, and despawns entities that died or
//     left the client's interest area.

#include "dc/net/replicator.hpp"

#include "dc/core/profile.hpp"

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

namespace dc::net {
namespace {

constexpr Tick kUnloadGraceTicks = 60; // 2 s at 30 Hz

struct ClientState {
    // Chunk -> last tick it was wanted.
    std::unordered_map<world::ChunkCoord, Tick, world::ChunkCoordHash> held;
    std::unordered_set<EntityId> knownEntities;
    // Map tiles sent (tile -> revision) and homes sent, to send only changes.
    std::unordered_map<world::MapTileCoord, u32, world::MapTileCoordHash> mapSent;
    std::vector<PlayerHome> homesSent;
    bool mapBacklog = true; // the last check hit the cap (or none ran yet): check again next tick
};

// How often the held chunks are checked for new or changed map tiles.
constexpr Tick kMapCheckTicks = 10;

} // namespace

struct Replicator::Impl {
    ReplicatorSettings settings;
    std::unordered_map<ConnectionId, ClientState> clients;
    // Scratch, reused across calls.
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> wanted;
    std::unordered_set<EntityId> visible;
    std::unordered_set<world::MapTileCoord, world::MapTileCoordHash> tiles;
};

Replicator::Replicator(const ReplicatorSettings& settings) : m_impl(std::make_unique<Impl>()) {
    m_impl->settings = settings;
}
Replicator::~Replicator() = default;

void Replicator::addClient(ConnectionId c) {
    m_impl->clients.try_emplace(c);
}
void Replicator::removeClient(ConnectionId c) {
    m_impl->clients.erase(c);
}

ServerUpdate Replicator::buildUpdate(ConnectionId client, const ReplicationInput& in) {
    DC_PROFILE_ZONE();
    ServerUpdate u;
    u.tick = in.tick;
    u.acks.assign(in.acks.begin(), in.acks.end());
    u.dayClock = in.dayClock;
    u.dayLength = in.dayLength;

    auto found = m_impl->clients.find(client);
    if (found == m_impl->clients.end())
        return u;
    ClientState& cs = found->second;

    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash>& wanted = m_impl->wanted;
    wanted.clear();
    wanted.insert(in.wantedChunks.begin(), in.wantedChunks.end());

    u.inventories.assign(in.inventories.begin(), in.inventories.end());
    u.containers.assign(in.containers.begin(), in.containers.end());
    u.effects.assign(in.effects.begin(), in.effects.end());
    u.chat.assign(in.chat.begin(), in.chat.end());
    u.progress.assign(in.progress.begin(), in.progress.end());

    // Edits first, against the chunks held before this update.
    for (const BlockEdit& e : in.edits)
        if (cs.held.contains(world::chunkOf(e.voxel)))
            u.edits.push_back(e);
    // Sign text changes likewise (a chunk sent below carries its text with it).
    for (const world::SignText& s : in.signEdits)
        if (cs.held.contains(world::chunkOf(s.voxel)))
            u.signs.push_back(s);

    // Refresh "last wanted" and unload chunks that have been unwanted too long.
    for (auto it = cs.held.begin(); it != cs.held.end();) {
        if (wanted.contains(it->first)) {
            it->second = in.tick;
            ++it;
        } else if (in.tick - it->second >= kUnloadGraceTicks) {
            u.unloadChunks.push_back(it->first);
            it = cs.held.erase(it);
        } else {
            ++it;
        }
    }

    // New chunks, nearest first, within the caps. Chunks the server has not
    // generated yet are skipped and picked up on a later tick.
    if (in.world) {
        usize bytes = 0;
        for (const world::ChunkCoord& c : in.wantedChunks) {
            if (u.chunks.size() >= m_impl->settings.maxChunksPerUpdate)
                break;
            if (cs.held.contains(c))
                continue;
            const world::ChunkData* data = in.world->findChunk(c);
            if (!data)
                continue;
            std::vector<std::byte> encoded = world::encodeChunk(*data);
            // Always allow one chunk per update so an oversized chunk cannot stall the stream.
            if (!u.chunks.empty() && bytes + encoded.size() > m_impl->settings.maxChunkBytesPerUpdate)
                break;
            bytes += encoded.size();
            u.chunks.push_back({c, std::move(encoded)});
            cs.held.emplace(c, in.tick);
            if (in.signs)
                in.signs->collectChunk(c, u.signs);
        }
    }

    // Entities in the interest area (any wanted chunk).
    std::unordered_set<EntityId>& visible = m_impl->visible;
    visible.clear();
    for (const EntityState& e : in.entities) {
        if (!wanted.contains(world::chunkOf(world::voxelAt(e.position))))
            continue;
        u.entities.push_back(e);
        visible.insert(e.id);
    }
    for (auto it = cs.knownEntities.begin(); it != cs.knownEntities.end();) {
        if (!visible.contains(*it)) {
            u.despawned.push_back(*it);
            it = cs.knownEntities.erase(it);
        } else {
            ++it;
        }
    }
    cs.knownEntities.insert(visible.begin(), visible.end());

    for (const PlayerHome& h : in.homes) {
        auto it = std::find_if(cs.homesSent.begin(), cs.homesSent.end(),
                               [&](const PlayerHome& x) { return x.player == h.player; });
        if (it != cs.homesSent.end() && *it == h)
            continue;
        if (it == cs.homesSent.end())
            cs.homesSent.push_back(h);
        else
            *it = h;
        u.homes.push_back(h);
    }

    // Map tiles under the chunks the client holds: new ones and newer
    // revisions, a few per update. Tiles stay with the client after their
    // chunks unload (the map remembers where you have been).
    if (in.map && in.map->tileCount() > 0 && (in.tick % kMapCheckTicks == 0 || cs.mapBacklog)) {
        auto& tiles = m_impl->tiles;
        tiles.clear();
        for (const auto& [c, t] : cs.held)
            tiles.insert(world::MapTileCoord{c.v.x, c.v.z});
        for (const world::MapTileCoord& tc : tiles) {
            if (u.mapTiles.size() >= m_impl->settings.maxMapTilesPerUpdate)
                break;
            const world::MapTile* t = in.map->tile(tc);
            if (!t)
                continue;
            auto [it, fresh] = cs.mapSent.try_emplace(tc, t->revision);
            if (!fresh && it->second == t->revision)
                continue;
            it->second = t->revision;
            u.mapTiles.push_back(*t);
        }
        cs.mapBacklog = u.mapTiles.size() >= m_impl->settings.maxMapTilesPerUpdate;
    }
    return u;
}

} // namespace dc::net
