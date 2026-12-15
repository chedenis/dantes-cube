#pragma once
// Statistics and advancements on the server (workstream Q2, private to sim).
//
// The Sim feeds it events (movement steps, breaks, kills, damage, inventory
// changes) and calls tick() once per tick; it counts PlayerStats, awards
// advancements from SimConfig::advancements once their needs are met (checked
// every few ticks per player), announces them in chat and produces the
// ProgressSnapshots that go to each player's own client.

#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "dc/items/content.hpp"
#include "dc/items/progress.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::sim {

class ProgressTracker {
public:
    using Say = std::function<void(net::ChatMessage)>;

    ProgressTracker(const SimConfig& config, const world::BlockRegistry& registry, Say say);

    // A player joined: restores their saved mode, statistics and advancements
    // (when `saved` is set) and remembers what they carry, so only items that
    // arrive later count as obtained.
    void join(PlayerInfo& p, const items::SavedProgress* saved);
    void leave(net::PlayerId player);
    items::SavedProgress saved(const PlayerInfo& p) const;

    // One movement step of a command: distances, jumps.
    void moved(PlayerInfo& p, const world::MoveState& before, const world::MoveInput& in, bool inFluid);
    // The player's inventory may have changed: counts obtained.<item>.
    void inventoryChanged(PlayerInfo& p);
    void blockBroken(PlayerInfo& p, world::BlockId block);
    void blockPlaced(PlayerInfo& p, world::BlockId block);
    void crafted(PlayerInfo& p, items::ItemId item, u32 count);
    void hurt(PlayerInfo& p, u16 amount);
    void died(PlayerInfo& p, std::string_view cause);
    void wantStats(net::PlayerId player);

    // Once per tick, after commands: play time, depth, biomes visited, and
    // advancement checks (each player every kCheckTicks).
    void tick(std::span<PlayerInfo> players, net::Tick now, const worldgen::Generator& generator);

    bool grant(PlayerInfo& p, std::string_view name);   // parent must be earned
    bool revoke(PlayerInfo& p, std::string_view name);  // its children go too
    // Advancements now met (ignoring the check interval), for commands and tests.
    void checkNow(PlayerInfo& p);

    // Snapshots for players whose advancements changed or who asked for stats.
    void appendSnapshots(std::span<const PlayerInfo> players, net::Tick now, std::vector<net::ProgressSnapshot>& out);

    static constexpr u32 kCheckTicks = 10;
    static constexpr u32 kStatsIntervalTicks = 15; // at most two statistics answers a second

private:
    struct Per {
        f32 walk = 0.0f, sprint = 0.0f, swim = 0.0f, fly = 0.0f, climb = 0.0f, fall = 0.0f; // metres not yet counted
        std::unordered_map<items::ItemId, u32> carried; // item counts at the last look
        bool advancementsDirty = true;
        bool wantStats = false;
        net::Tick statsSentAt = 0;
        bool statsSent = false;
    };
    Per& per(net::PlayerId id) { return m_per[id]; }
    void award(PlayerInfo& p, const items::Advancement& a);
    std::string_view itemName(items::ItemId item) const;
    std::string_view blockName(world::BlockId block) const;

    const SimConfig& m_config;
    const world::BlockRegistry& m_registry;
    Say m_say;
    std::unordered_map<net::PlayerId, Per> m_per;
    std::string m_key; // scratch
};

} // namespace dc::sim
