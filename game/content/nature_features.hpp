#pragma once
// Natural raw materials the terrain generator does not place by itself:
// trees, plants and cactus chosen by the column's biome (docs/biomes.md),
// gravel pockets in the soil and clay in beach sand. Every crafting chain starts
// from these (see game/assets/data/content.dcc). Pure and deterministic like
// worldgen::Generator::generate(): structures that cross chunk borders are
// decided from the seed and column alone, so neighbouring chunks agree.
#include <array>
#include <functional>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "dc/sim/growth.hpp"
#include "dc/world/block.hpp"
#include "dc/worldgen/generator.hpp"

namespace dc::game {

struct NatureBlocks {
    world::BlockId grass = world::kInvalidBlock, dirt = world::kInvalidBlock, sand = world::kInvalidBlock;
    world::BlockId oakLog = world::kInvalidBlock, oakLeaves = world::kInvalidBlock;
    world::BlockId pineLog = world::kInvalidBlock, pineNeedles = world::kInvalidBlock;
    world::BlockId blackwoodLog = world::kInvalidBlock, blackwoodLeaves = world::kInvalidBlock;
    world::BlockId gravel = world::kInvalidBlock, clay = world::kInvalidBlock;
    world::BlockId tallGrass = world::kInvalidBlock, flowerRed = world::kInvalidBlock,
                   flowerGold = world::kInvalidBlock;
    // Biome blocks (game::registerBiomeBlocks).
    world::BlockId podzol = world::kInvalidBlock, snowyGrass = world::kInvalidBlock, redSand = world::kInvalidBlock,
                   mud = world::kInvalidBlock;
    world::BlockId birchLog = world::kInvalidBlock, birchLeaves = world::kInvalidBlock;
    world::BlockId jungleLog = world::kInvalidBlock, jungleLeaves = world::kInvalidBlock;
    world::BlockId acaciaLog = world::kInvalidBlock, acaciaLeaves = world::kInvalidBlock;
    world::BlockId darkOakLog = world::kInvalidBlock, darkOakLeaves = world::kInvalidBlock;
    world::BlockId cherryLog = world::kInvalidBlock, cherryLeaves = world::kInvalidBlock;
    world::BlockId cactus = world::kInvalidBlock, deadBush = world::kInvalidBlock, dryGrass = world::kInvalidBlock,
                   fern = world::kInvalidBlock, pinkPetals = world::kInvalidBlock, allium = world::kInvalidBlock,
                   cornflower = world::kInvalidBlock, bamboo = world::kInvalidBlock;
    // Food plants (game::registerPlantBlocks) and the water sugar cane grows beside.
    world::BlockId melon = world::kInvalidBlock, pumpkin = world::kInvalidBlock, sugarCane = world::kInvalidBlock,
                   water = world::kInvalidBlock;
    // Cross plants are only placed once the mesher draws them (the shaped-blocks
    // work registers tall_grass with them); until then they would be invisible.
    bool crossPlants = false;

    // Looks every block up by name; anything not registered is simply not placed.
    static NatureBlocks find(const world::BlockRegistry& registry);
};

// Ground that another pass reshapes (a town flattening its plaza, say): discs
// (x, z, radius in metres) whose terrain no longer matches surfaceHeight().
// Trees never grow within kReachXZ of one, so none is left floating over
// lowered ground or buried in raised ground. Called once per chunk with the
// chunk's XZ bounds (inclusive); return every disc that may overlap them.
// Must be pure and deterministic, like a FeaturePass.
using ReservedGround = std::function<std::vector<ivec3>(const worldgen::Generator&, ivec2 lo, ivec2 hi)>;

class NatureFeatures final : public worldgen::FeaturePass {
public:
    // `registry` must outlive the pass (it builds a terrain-only generator from
    // it to look at the ground above a chunk; see trees()).
    NatureFeatures(const world::BlockRegistry& registry, ReservedGround reserved = {})
        : m_registry(&registry), m_b(NatureBlocks::find(registry)), m_reserved(std::move(reserved)) {}
    void apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const override;

    // Tree grid: one candidate per kCell x kCell columns.
    static constexpr i32 kCell = 6;
    // Crown radius plus a margin: how far a tree reaches from its trunk
    // (acacia canopies lean two metres off the trunk).
    static constexpr i32 kReachXZ = 6;
    // Food plants: one 16 x 16 cell in kPatchOdds holds a melon or pumpkin
    // patch (by biome), kPatchFill % of whose free columns get a fruit; sugar
    // cane takes kSugarCaneChance % of the free columns of soil beside water.
    static constexpr u64 kPatchOdds = 12;
    static constexpr u64 kPatchFill = 35;
    static constexpr u64 kSugarCaneChance = 30;

private:
    void trees(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void plants(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void pockets(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void foodPlant(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk,
                   const std::array<world::BlockId, world::kChunkVolume>& dense, i32 x, i32 z, u64 h,
                   bool patch) const;
    bool isFoliage(world::BlockId b) const;

    // Terrain only (no feature passes) for a seed, built once and shared.
    const worldgen::Generator& terrainOnly(const worldgen::Generator& g) const;

    const world::BlockRegistry* m_registry;
    NatureBlocks m_b;
    ReservedGround m_reserved;
    mutable std::mutex m_terrainMutex;
    mutable std::unordered_map<u64, std::unique_ptr<worldgen::Generator>> m_terrain;
};

std::shared_ptr<const worldgen::FeaturePass> makeNatureFeatures(const world::BlockRegistry& registry,
                                                                ReservedGround reserved = {});

// Saplings (game/content/sapling_blocks.hpp) planted on soil grow into the
// nature pass's tree of the same wood after a few minutes, where the trunk
// has room. Pass it as SimConfig::growth.
std::shared_ptr<const sim::GrowthRules> makeTreeGrowth(const world::BlockRegistry& registry);

} // namespace dc::game
