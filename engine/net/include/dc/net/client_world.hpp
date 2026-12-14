#pragma once
// A client's replicated copy of the world (frozen interface). Split-screen
// players share one ClientWorld, so chunks and meshes exist once per machine.

#include <optional>
#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"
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
    // Text of the signs in loaded chunks (dropped with their chunk, and when
    // an edit turns the voxel into something that is not a sign).
    const world::SignStore& signs() const { return m_signs; }

private:
    world::World m_world;
    std::vector<EntityState> m_entities;
    std::vector<CommandAck> m_acks;
    std::vector<InventorySnapshot> m_inventories;
    std::vector<ContainerSnapshot> m_containers;
    std::vector<EffectsSnapshot> m_effects;
    world::SignStore m_signs;
    Tick m_lastTick = 0;
};

} // namespace dc::net
