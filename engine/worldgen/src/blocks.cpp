#include "internal.hpp"

namespace dc::worldgen {

using world::BlockDesc;

WorldgenBlocks registerWorldgenBlocks(world::BlockRegistry& r) {
    auto add = [&](BlockDesc d) {
        const auto id = r.add(d);
        return id != world::kInvalidBlock ? id : r.find(d.name).value_or(world::kInvalidBlock);
    };
    auto rock = [](const char* name, f32 hardness, u8 light = 0) {
        BlockDesc d = BlockDesc::uniform(name, name);
        d.hardness = hardness;
        d.lightEmission = light;
        return d;
    };

    WorldgenBlocks b;
    // Own top/bottom texture so stacked deepstone does not show stripes (game/assets/textures/blocks).
    BlockDesc deep = rock("deepstone", 2.0f);
    deep.faceTextures[static_cast<usize>(world::Face::PosY)] = "deepstone_top";
    deep.faceTextures[static_cast<usize>(world::Face::NegY)] = "deepstone_top";
    b.deepstone = add(deep);
    b.coalOre = add(rock("coal_ore", 1.5f));
    b.ironOre = add(rock("iron_ore", 2.0f));
    b.goldOre = add(rock("gold_ore", 2.5f));
    b.garnetOre = add(rock("garnet_ore", 3.0f, 3));
    b.obsidian = add(rock("obsidian", 8.0f));
    b.ash = add(rock("ash", 0.6f));
    b.brimstone = add(rock("brimstone", 2.5f, 4));
    b.bone = add(rock("bone", 1.5f));

    BlockDesc lava = rock("lava", -1.0f, 15);
    lava.solid = false;
    b.lava = add(lava);

    b.hellfireOre = add(rock("hellfire_ore", 4.0f, 9));
    return b;
}

namespace detail {

Palette makePalette(const world::CoreBlocks& core, const WorldgenBlocks& x) {
    auto pick = [](BlockId id, BlockId fallback) { return id != world::kInvalidBlock ? id : fallback; };
    Palette p;
    p.stone = pick(core.stone, world::kAir);
    p.dirt = pick(core.dirt, p.stone);
    p.grass = pick(core.grass, p.dirt);
    p.sand = pick(core.sand, p.dirt);
    p.hellrock = pick(core.hellrock, p.stone);
    p.deepstone = pick(x.deepstone, p.stone);
    p.coalOre = pick(x.coalOre, p.stone);
    p.ironOre = pick(x.ironOre, p.stone);
    p.goldOre = pick(x.goldOre, p.deepstone);
    p.garnetOre = pick(x.garnetOre, p.deepstone);
    p.obsidian = pick(x.obsidian, p.hellrock);
    p.ash = pick(x.ash, p.hellrock);
    p.brimstone = pick(x.brimstone, p.hellrock);
    p.bone = pick(x.bone, p.hellrock);
    p.lava = pick(x.lava, world::kAir);
    p.hellfireOre = pick(x.hellfireOre, p.hellrock);
    return p;
}

} // namespace detail
} // namespace dc::worldgen
