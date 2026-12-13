#include "shaped_blocks.hpp"

#include "dc/world/shapes.hpp"

namespace dc::game {

using world::BlockDesc;
using world::BlockId;
using world::BlockShape;

namespace {

// A shaped block that looks like `base` (same face textures and hardness).
BlockDesc like(const world::BlockRegistry& r, BlockId base, std::string name, BlockShape shape) {
    const world::BlockInfo& b = r.info(base);
    const auto stems = r.textureNames();
    BlockDesc d;
    d.name = std::move(name);
    d.shape = shape;
    d.hardness = b.hardness;
    for (u32 f = 0; f < world::kFaceCount; ++f)
        d.faceTextures[f] = stems[b.faceTexture[f]];
    return d;
}

BlockDesc plant(const char* name) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.shape = BlockShape::Cross;
    d.solid = false;
    d.opaque = false;
    d.cutout = true;
    d.hardness = 0.0f;
    return d;
}

} // namespace

ShapedBlocks registerShapedBlocks(world::BlockRegistry& r) {
    ShapedBlocks s;
    // Plants first: their texture layers already sit right after the worldgen ones.
    s.tallGrass = world::addShapedFamily(r, plant("tall_grass"));
    s.flowerRed = world::addShapedFamily(r, plant("flower_red"));
    s.flowerGold = world::addShapedFamily(r, plant("flower_gold"));

    BlockDesc ladder = BlockDesc::uniform("ladder", "ladder");
    ladder.shape = BlockShape::Ladder;
    ladder.hardness = 0.5f;
    s.ladder = world::addShapedFamily(r, ladder);

    struct Mat {
        const char* prefix;
        const char* base;
    };
    static constexpr Mat kMaterials[] = {{"oak", "oak_planks"},         {"pine", "pine_planks"},
                                         {"cobblestone", "cobblestone"}, {"stone", "stone"},
                                         {"stone_bricks", "stone_bricks"}, {"blackwood", "blackwood_planks"}};
    for (const Mat& m : kMaterials) {
        const auto base = r.find(m.base);
        if (!base)
            continue;
        ShapedBlocks::Material mat;
        mat.base = *base;
        mat.stairs = world::addShapedFamily(r, like(r, *base, std::string(m.prefix) + "_stairs", BlockShape::Stairs));
        mat.slab = world::addShapedFamily(r, like(r, *base, std::string(m.prefix) + "_slab", BlockShape::Slab));
        s.materials.push_back(mat);
    }

    auto fence = [&](const char* name, const char* planks) {
        const auto base = r.find(planks);
        return base ? world::addShapedFamily(r, like(r, *base, name, BlockShape::Fence)) : world::kInvalidBlock;
    };
    s.oakFence = fence("oak_fence", "oak_planks");
    s.pineFence = fence("pine_fence", "pine_planks");
    s.blackwoodFence = fence("blackwood_fence", "blackwood_planks");
    return s;
}

} // namespace dc::game
