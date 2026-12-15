// Applies ServerUpdates to a client's world copy (WS8).
//
// The server sends two kinds of update each tick (see sim/src/server.cpp):
//   * reliable, ordered: chunks, unloads, block edits, despawns;
//   * unreliable, latest-wins: entity states and command acks.
// Unreliable updates can arrive late or out of order, so entity and ack data
// older than the newest tick already seen is ignored; otherwise a stale packet
// could resurrect a despawned entity or rewind prediction.

#include "dc/net/client_world.hpp"

#include <algorithm>

namespace dc::net {

ClientWorld::ClientWorld(const world::BlockRegistry& registry) : m_world(registry) {}
ClientWorld::~ClientWorld() = default;

void ClientWorld::apply(const ServerUpdate& u) {
    for (const ChunkSnapshot& s : u.chunks)
        if (auto data = world::decodeChunk(s.data))
            m_world.insertChunk(s.coord, std::move(*data));
    for (const world::ChunkCoord& c : u.unloadChunks) {
        m_world.removeChunk(c);
        m_signs.eraseChunk(c);
    }
    const world::BlockRegistry& reg = m_world.registry();
    const auto blockCount = static_cast<world::BlockId>(reg.size());
    for (const BlockEdit& e : u.edits)
        if (e.block < blockCount) {
            m_world.setBlock(e.voxel, e.block);
            if (!world::isSign(reg.info(e.block)))
                m_signs.erase(e.voxel);
        }
    // Sign text after the chunks and edits it belongs to; only for loaded chunks.
    for (const world::SignText& s : u.signs)
        if (m_world.hasChunk(world::chunkOf(s.voxel)))
            m_signs.set(s.voxel, s.lines);

    // Inventories travel on the reliable channel, in order: the latest one wins.
    for (const InventorySnapshot& inv : u.inventories) {
        auto it = std::find_if(m_inventories.begin(), m_inventories.end(),
                               [&](const InventorySnapshot& x) { return x.player == inv.player; });
        if (it == m_inventories.end())
            m_inventories.push_back(inv);
        else
            *it = inv;
    }

    for (EntityId id : u.despawned)
        std::erase_if(m_entities, [&](const EntityState& x) { return x.id == id; });

    const bool stale = u.tick < m_lastTick;
    if (!stale) {
        m_dayClock = u.dayClock;
        m_dayLength = u.dayLength;
        for (const EntityState& e : u.entities) {
            auto it = std::find_if(m_entities.begin(), m_entities.end(),
                                   [&](const EntityState& x) { return x.id == e.id; });
            if (it == m_entities.end())
                m_entities.push_back(e);
            else
                *it = e;
        }
        for (const CommandAck& a : u.acks) {
            auto it = std::find_if(m_acks.begin(), m_acks.end(),
                                   [&](const CommandAck& x) { return x.player == a.player; });
            if (it == m_acks.end())
                m_acks.push_back(a);
            else if (a.lastSequence >= it->lastSequence)
                *it = a;
        }
    }
    for (const ContainerSnapshot& c : u.containers) {
        std::erase_if(m_containers, [&](const ContainerSnapshot& x) { return x.player == c.player; });
        if (c.kind != ContainerKind::None)
            m_containers.push_back(c);
    }
    for (const EffectsSnapshot& e : u.effects) {
        std::erase_if(m_effects, [&](const EffectsSnapshot& x) { return x.player == e.player; });
        m_effects.push_back(e);
    }
    // Homes and map tiles arrive reliably, in order: the latest wins.
    for (const PlayerHome& h : u.homes) {
        std::erase_if(m_homes, [&](const PlayerHome& x) { return x.player == h.player; });
        m_homes.push_back(h);
    }
    for (const world::MapTile& t : u.mapTiles)
        m_map.apply(t);
    m_lastTick = std::max(m_lastTick, u.tick);
}

const PlayerHome* ClientWorld::home(PlayerId player) const {
    for (const PlayerHome& h : m_homes)
        if (h.player == player)
            return &h;
    return nullptr;
}

std::optional<CommandAck> ClientWorld::latestAck(PlayerId player) const {
    for (const CommandAck& a : m_acks)
        if (a.player == player)
            return a;
    return std::nullopt;
}

const InventorySnapshot* ClientWorld::inventory(PlayerId player) const {
    for (const InventorySnapshot& s : m_inventories)
        if (s.player == player)
            return &s;
    return nullptr;
}

const EffectsSnapshot* ClientWorld::effects(PlayerId player) const {
    for (const EffectsSnapshot& s : m_effects)
        if (s.player == player)
            return &s;
    return nullptr;
}

const ContainerSnapshot* ClientWorld::container(PlayerId player) const {
    for (const ContainerSnapshot& s : m_containers)
        if (s.player == player)
            return &s;
    return nullptr;
}

} // namespace dc::net
