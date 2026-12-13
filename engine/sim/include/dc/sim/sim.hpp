#pragma once
// The authoritative simulation (frozen interface). Runs at a fixed 30 Hz.
// Owns the world, players and entities; validates every edit. Has no
// graphics or window code, so it runs headless as a dedicated server.

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/creatures/settlement.hpp"
#include "dc/creatures/system.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::sim {

struct SimConfig {
    worldgen::Seed seed{0xDA17E5C0BEull};
    worldgen::GeneratorParams generator;  // terrain shape (tests use a flat, cave-free world)
    u32 tickRateHz = 30;
    i32 viewRadiusChunks = 8;           // horizontal and vertical chunk radius kept loaded per player
    f32 maxReach = 6.0f;                // metres; edits beyond this are rejected
    std::filesystem::path saveDir;      // empty = no saving
    // Creatures: animals, fish and villagers spawn and think on the server.
    bool spawnCreatures = true;
    creatures::CreatureConfig creatures;
    // Where villagers live (towns). Null = no villagers.
    std::shared_ptr<const creatures::SettlementSource> settlements;
};

struct TickResult {
    net::Tick tick = 0;
    std::vector<net::BlockEdit> edits;        // accepted this tick, in order
    std::vector<net::EntityState> entities;   // every live entity
    std::vector<net::EntityId> despawned;
    std::vector<net::CommandAck> acks;        // one per player that sent commands
};

struct PlayerInfo {
    net::PlayerId id = net::kInvalidPlayer;
    net::EntityId entity = net::kInvalidEntity;
    std::string name;
    world::MoveState move;
    f32 pitch = 0.0f;
    u32 lastSequence = 0;
    u16 health = 20;
    u16 maxHealth = 20;
    u32 deaths = 0;
};

class Sim : NonCopyable {
public:
    Sim(const world::BlockRegistry& registry, const SimConfig& config);
    ~Sim();

    net::PlayerId addPlayer(std::string_view name);
    void removePlayer(net::PlayerId player);
    const PlayerInfo* player(net::PlayerId id) const;
    std::span<const PlayerInfo> players() const;

    // Applies commands (any order, any players; stale sequences are ignored),
    // advances one fixed step, and streams chunks in and out around players.
    TickResult tick(std::span<const net::PlayerCommand> commands);

    // Chunks a player should have loaded, nearest first.
    std::vector<world::ChunkCoord> chunksNear(net::PlayerId player) const;

    const world::World& world() const;
    const worldgen::Generator& generator() const;
    net::Tick currentTick() const;
    f32 tickSeconds() const { return 1.0f / static_cast<f32>(m_config.tickRateHz); }
    const SimConfig& config() const { return m_config; }

    // Server-side creatures (spawning, AI, debug stats).
    creatures::CreatureSystem& creatureSystem();
    const creatures::CreatureSystem& creatureSystem() const;

    // Hurts a player. At 0 health the player respawns at the world spawn with
    // full health (deaths counts it). Fluids (drowning, lava) and creatures use this.
    void damagePlayer(net::PlayerId player, u16 amount, creatures::DamageCause cause);

    // Writes dirty chunks and metadata to config.saveDir.
    bool save();

private:
    struct Impl;
    SimConfig m_config;
    std::unique_ptr<Impl> m_impl;
};

// Chunk coordinates within `radius` chunks of `centre` (a sphere), nearest first.
std::vector<world::ChunkCoord> chunksInRadius(world::ChunkCoord centre, i32 radius);

} // namespace dc::sim
