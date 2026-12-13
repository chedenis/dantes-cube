#pragma once
// Natural raw materials the terrain generator does not place by itself:
// trees, plants and cactus chosen by the column's biome (docs/biomes.md),
// gravel pockets in the soil and clay in beach sand. Every crafting chain starts
// from these (see game/assets/data/content.dcc). Pure and deterministic like
// worldgen::Generator::generate(): structures that cross chunk borders are
// decided from the seed and column alone, so neighbouring chunks agree.
#include <functional>
#include <memory>
#include <vector>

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
    explicit NatureFeatures(const NatureBlocks& blocks, ReservedGround reserved = {})
        : m_b(blocks), m_reserved(std::move(reserved)) {}
    void apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const override;

    // Tree grid: one candidate per kCell x kCell columns.
    static constexpr i32 kCell = 6;
    // Crown radius plus a margin: how far a tree reaches from its trunk
    // (acacia canopies lean two metres off the trunk).
    static constexpr i32 kReachXZ = 6;

private:
    void trees(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void plants(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void pockets(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    bool isFoliage(world::BlockId b) const;

    NatureBlocks m_b;
    ReservedGround m_reserved;
};

std::shared_ptr<const worldgen::FeaturePass> makeNatureFeatures(const world::BlockRegistry& registry,
                                                                ReservedGround reserved = {});

} // namespace dc::game
