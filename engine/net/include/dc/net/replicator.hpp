#pragma once
// Server-side replication (frozen interface): decides what each connected
// client needs this tick. One client may host several split-screen players,
// so replication is per connection, with the union of their interest areas.
//
// Inputs are plain data so net does not depend on sim.

#include <span>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/map.hpp"
#include "dc/world/signs.hpp"
#include "dc/world/world.hpp"

namespace dc::net {

struct ReplicationInput {
    Tick tick = 0;
    const world::World* world = nullptr;
    // Chunks this client should have, nearest first (union of its players' sim.chunksNear()).
    std::span<const world::ChunkCoord> wantedChunks;
    std::span<const EntityState> entities;  // all entities; replicator filters by interest
    std::span<const BlockEdit> edits;       // edits applied this tick
    std::span<const CommandAck> acks;       // acks for this client's players
    std::span<const InventorySnapshot> inventories; // changed inventories of this client's players
    std::span<const ContainerSnapshot> containers;  // changed open containers of this client's players
    std::span<const EffectsSnapshot> effects;       // changed status effects of this client's players
    const world::SignStore* signs = nullptr;        // all sign text (sent with each new chunk)
    std::span<const world::SignText> signEdits;     // sign text changed this tick (empty lines = removed)
    u32 dayClock = 0;                               // ServerUpdate::dayClock
    u32 dayLength = 0;                              // ServerUpdate::dayLength (0 = no cycle)
    std::span<const ChatMessage> chat;              // chat for this client's players (and broadcasts)
    std::span<const ProgressSnapshot> progress;     // statistics/advancements of this client's players
    std::span<const PlayerHome> homes;              // current homes of this client's players (sent when changed)
    const world::MapStore* map = nullptr;           // the world map; tiles under wantedChunks are sent when new or changed
};

struct ReplicatorSettings {
    u32 maxChunksPerUpdate = 8;        // bandwidth cap per tick
    u32 maxChunkBytesPerUpdate = 256 * 1024;
    u32 maxMapTilesPerUpdate = 16;     // 4 KiB each before run-length coding
};

class Replicator : NonCopyable {
public:
    explicit Replicator(const ReplicatorSettings& settings = {});
    ~Replicator();

    void addClient(ConnectionId client);
    void removeClient(ConnectionId client);

    // Builds the next update for one client and records what it has been sent.
    ServerUpdate buildUpdate(ConnectionId client, const ReplicationInput& input);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc::net
