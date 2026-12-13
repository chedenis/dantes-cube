// WS0 reference implementation of applying a ServerUpdate. WS8 owns this file.

#include "dc/net/client_world.hpp"

#include <algorithm>

namespace dc::net {

ClientWorld::ClientWorld(const world::BlockRegistry& registry) : m_world(registry) {}
ClientWorld::~ClientWorld() = default;

void ClientWorld::apply(const ServerUpdate& u) {
    for (const ChunkSnapshot& s : u.chunks)
        if (auto data = world::decodeChunk(s.data))
            m_world.insertChunk(s.coord, std::move(*data));
    for (const world::ChunkCoord& c : u.unloadChunks)
        m_world.removeChunk(c);
    for (const BlockEdit& e : u.edits)
        m_world.setBlock(e.voxel, e.block);

    for (const EntityState& e : u.entities) {
        auto it = std::find_if(m_entities.begin(), m_entities.end(), [&](const EntityState& x) { return x.id == e.id; });
        if (it == m_entities.end())
            m_entities.push_back(e);
        else
            *it = e;
    }
    std::erase_if(m_entities, [&](const EntityState& x) {
        return std::find(u.despawned.begin(), u.despawned.end(), x.id) != u.despawned.end();
    });

    for (const CommandAck& a : u.acks) {
        auto it = std::find_if(m_acks.begin(), m_acks.end(), [&](const CommandAck& x) { return x.player == a.player; });
        if (it == m_acks.end())
            m_acks.push_back(a);
        else
            *it = a;
    }
    m_lastTick = std::max(m_lastTick, u.tick);
}

std::optional<CommandAck> ClientWorld::latestAck(PlayerId player) const {
    for (const CommandAck& a : m_acks)
        if (a.player == player)
            return a;
    return std::nullopt;
}

} // namespace dc::net
