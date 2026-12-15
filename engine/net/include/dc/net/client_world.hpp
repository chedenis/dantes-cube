#pragma once
// A client's replicated copy of the world (frozen interface). Split-screen
// players share one ClientWorld, so chunks and meshes exist once per machine.

#include <optional>
#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/map.hpp"
#include "dc/world/signs.hpp"
#include "dc/world/world.hpp"

namespace dc::net {

class ClientWorld : NonCopyable {
public:
    explicit ClientWorld(const world::BlockRegistry& registry);
    ~ClientWorld();

    // Applies chunks, unloads, edits, sign text, entities and acks from the server.
    // Changed chunks show up in world().drainDirty() for meshing.
    void apply(const ServerUpdate& update);

    world::World& world() { return m_world; }
    const world::World& world() const { return m_world; }

    std::span<const EntityState> entities() const { return m_entities; }
    std::optional<CommandAck> latestAck(PlayerId player) const;
    // Latest inventory the server sent for a local player, or null.
    const InventorySnapshot* inventory(PlayerId player) const;
    // The container a local player has open (latest server copy), or null.
    const ContainerSnapshot* container(PlayerId player) const;
    // A local player's status effects (latest server copy), or null before any arrived.
    const EffectsSnapshot* effects(PlayerId player) const;
    Tick lastServerTick() const { return m_lastTick; }
    // Day/night from the latest update: the server's day clock and day length
    // in ticks (0 = the server runs no cycle). See dc/world/day_cycle.hpp.
    u32 dayClock() const { return m_dayClock; }
    u32 dayLength() const { return m_dayLength; }
    // Text of the signs in loaded chunks (dropped with their chunk, and when
    // an edit turns the voxel into something that is not a sign).
    const world::SignStore& signs() const { return m_signs; }
    // Map tiles the server sent (kept when their chunks unload, so the map
    // still shows where you have been).
    const world::MapStore& map() const { return m_map; }
    // A local player's home (bed or world spawn), or null before the server sent it.
    const PlayerHome* home(PlayerId player) const;

private:
    world::World m_world;
    std::vector<EntityState> m_entities;
    std::vector<CommandAck> m_acks;
    std::vector<InventorySnapshot> m_inventories;
    std::vector<ContainerSnapshot> m_containers;
    std::vector<EffectsSnapshot> m_effects;
    world::SignStore m_signs;
    world::MapStore m_map;
    std::vector<PlayerHome> m_homes;
    Tick m_lastTick = 0;
    u32 m_dayClock = 0;
    u32 m_dayLength = 0;
};

} // namespace dc::net
