#pragma once
// Natural raw materials the terrain generator does not place by itself:
// oak, pine and blackwood trees, tall grass and flowers on grass, gravel
// pockets in the soil and clay in beach sand. Every crafting chain starts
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
    // Crown radius plus a margin: how far a tree reaches from its trunk.
    static constexpr i32 kReachXZ = 3;

private:
    void trees(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void plants(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;
    void pockets(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const;

    NatureBlocks m_b;
    ReservedGround m_reserved;
};

std::shared_ptr<const worldgen::FeaturePass> makeNatureFeatures(const world::BlockRegistry& registry,
                                                                ReservedGround reserved = {});

} // namespace dc::game
