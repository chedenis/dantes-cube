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
    u32 fluidUpdatesPerTick = 4096;     // flow-sim cell updates per tick; the rest wait for the next tick
};

struct TickResult {
    net::Tick tick = 0;
    std::vector<net::BlockEdit> edits;        // accepted this tick, in order
    std::vector<net::EntityState> entities;   // every live entity
    std::vector<net::EntityId> despawned;
    std::vector<net::CommandAck> acks;        // one per player that sent commands
    u32 fluidUpdates = 0;                     // flow-sim cells stepped this tick (edits are in `edits`)
    u32 fluidPending = 0;                     // cells still scheduled
};

inline constexpr u16 kMaxBreathTicks = 300; // 10 s at 30 Hz

struct PlayerInfo {
    net::PlayerId id = net::kInvalidPlayer;
    net::EntityId entity = net::kInvalidEntity;
    std::string name;
    world::MoveState move;
    f32 pitch = 0.0f;
    u32 lastSequence = 0;
    // Ticks of air left while the eyes are under water (refills in air); at 0
    // the player drowns a little every second.
    u16 breath = kMaxBreathTicks;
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
