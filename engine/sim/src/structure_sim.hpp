#pragma once
// Structures in the sim (workstream M, dc/sim/structures.hpp): filling the
// loot chests that generation passes place, and running monster spawners.
//
// Loot: a generated chest is filled once per world. The voxels already filled
// are remembered and saved to <world>/structures.dcs, so an emptied chest in an
// unedited chunk (which is generated again, not loaded, when it comes back)
// stays empty:
//
//     dcstructures 1
//     filled 12 -40 7
//
// Spawners: every loaded spawner block is indexed (chunks are scanned when
// they load); a spawner whose block is gone is dropped from the index.

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "chests.hpp"
#include "dc/creatures/system.hpp"
#include "dc/items/content.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/world.hpp"

namespace dc::sim {

struct VoxelKeyHash {
    usize operator()(ivec3 v) const {
        return static_cast<usize>(static_cast<u32>(v.x) * 73856093u ^ static_cast<u32>(v.y) * 19349663u ^
                                  static_cast<u32>(v.z) * 83492791u);
    }
};

// Rolls a loot table into chest slots: each entry rolls on its own, its count
// is split into stacks of at most the item's stack size, and each stack goes
// into a random empty slot (items that find no slot are dropped). `rng` is the
// random state, advanced.
void rollLoot(const items::Content& content, const items::LootTable& table, u64& rng, ChestSlots& slots);

std::string encodeFilledChests(std::span<const ivec3> voxels);
std::vector<ivec3> decodeFilledChests(std::string_view text);

class StructureSim {
public:
    StructureSim(const SimConfig& config, const world::BlockRegistry& registry, const world::World& world,
                 creatures::CreatureSystem& creatures);

    // Generated chests in a chunk that was just generated (not loaded): each
    // one not filled before gets its loot (if its voxel holds a storage block
    // and `exists` says no slots are kept for it yet), appended to `out`.
    void fillGeneratedChests(const worldgen::Generator& generator, world::ChunkCoord chunk,
                             const std::function<bool(ivec3)>& exists, std::vector<SavedChest>& out);

    // Index the spawners in a chunk that just loaded / forget them on unload.
    void onChunkLoaded(world::ChunkCoord chunk);
    void onChunkUnloaded(world::ChunkCoord chunk);

    // Runs every spawner near a player.
    void tick(f32 dt, std::span<const PlayerInfo> players);

    usize spawnerCount() const { return m_spawners.size(); }
    std::vector<ivec3> filled() const;
    void setFilled(std::span<const ivec3> voxels);

    // Block light at `v` from light-emitting blocks nearby, ignoring walls
    // (emission minus the Manhattan distance), as spawners judge it. Only
    // light brighter than `above` is looked for (0 is returned otherwise).
    u8 approxBlockLight(ivec3 v, u8 above = 0) const;

private:
    struct Spawner {
        world::BlockId block = world::kInvalidBlock;
        creatures::ArchetypeId archetype = creatures::kNoArchetype;
        f32 delay = 0.0f; // seconds until the next burst
    };
    struct Rule {
        creatures::ArchetypeId archetype = creatures::kNoArchetype;
        bool valid = false;
    };
    bool active() const;
    void burst(ivec3 at, Spawner& s);
    f32 nextDelay();
    f32 rand01();

    const SimConfig& m_config;
    const world::BlockRegistry& m_registry;
    const world::World& m_world;
    creatures::CreatureSystem& m_creatures;
    std::vector<Rule> m_rules; // per block id
    std::unordered_map<ivec3, Spawner, VoxelKeyHash> m_spawners;
    std::unordered_set<ivec3, VoxelKeyHash> m_filled;
    std::vector<GeneratedChest> m_scratch;
    std::vector<creatures::Target> m_targets;
    std::vector<world::BlockId> m_dense;
    u8 m_maxEmission = 0;
    u64 m_rng = 0;
};

} // namespace dc::sim
