#include "internal.hpp"

#include "dc/world/fluid.hpp"

#include <string>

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
    BlockDesc deep = rock("deepstone", 4.5f);
    deep.faceTextures[static_cast<usize>(world::Face::PosY)] = "deepstone_top";
    deep.faceTextures[static_cast<usize>(world::Face::NegY)] = "deepstone_top";
    b.deepstone = add(deep);
    b.coalOre = add(rock("coal_ore", 4.5f));
    b.ironOre = add(rock("iron_ore", 4.5f));
    b.goldOre = add(rock("gold_ore", 5.0f));
    b.garnetOre = add(rock("garnet_ore", 6.75f));
    b.obsidian = add(rock("obsidian", 75.0f));
    b.ash = add(rock("ash", 0.75f));
    b.brimstone = add(rock("brimstone", 4.5f));
    b.bone = add(rock("bone", 3.0f));

    BlockDesc lava = rock("lava", -1.0f, 15);
    lava.solid = false;
    lava.opaque = false; // fluid surface: meshed by the translucent pass at its own height
    lava.fluid = world::Fluid::Lava;
    lava.fluidLevel = world::kFluidFull;
    lava.fluidSource = true;
    b.lava = add(lava);

    b.hellfireOre = add(rock("hellfire_ore", 45.0f));

    // Oceans: every water and lava level, then the reef blocks.
    const world::FluidBlocks fluids = world::registerFluidBlocks(r);
    b.water = fluids.water.source;
    auto plant = [&](const char* name) {
        BlockDesc d = BlockDesc::uniform(name, name);
        d.solid = false;
        d.opaque = false;
        d.hardness = 0.0f;
        d.shape = world::BlockShape::Cross;
        d.cutout = true;
        d.fluid = world::Fluid::Water; // waterlogged
        d.fluidLevel = world::kFluidFull;
        d.fluidSource = true;
        return add(d);
    };
    b.seaweed = plant("seaweed");
    static constexpr const char* kCoral[4] = {"red", "yellow", "blue", "pink"};
    for (usize i = 0; i < 4; ++i) {
        const std::string block = std::string("coral_block_") + kCoral[i];
        b.coralBlock[i] = add(rock(block.c_str(), 2.25f));
    }
    for (usize i = 0; i < 4; ++i) {
        const std::string fan = std::string("coral_fan_") + kCoral[i];
        b.coralFan[i] = plant(fan.c_str());
    }
    b.gravel = r.find("gravel").value_or(world::kInvalidBlock);
    b.clay = r.find("clay").value_or(world::kInvalidBlock);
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
    p.water = pick(x.water, world::kAir);
    p.seaweed = pick(x.seaweed, p.water);
    p.gravel = pick(x.gravel, p.sand);
    p.clay = pick(x.clay, p.sand);
    for (usize i = 0; i < 4; ++i) {
        p.coralBlock[i] = pick(x.coralBlock[i], p.sand);
        p.coralFan[i] = pick(x.coralFan[i], p.water);
    }
    p.snow = pick(x.snow, p.stone);
    p.snowyGrass = pick(x.snowyGrass, pick(x.snow, p.grass));
    p.podzol = pick(x.podzol, p.grass);
    p.mud = pick(x.mud, pick(x.clay, p.dirt));
    p.sandstone = pick(x.sandstone, p.sand);
    p.redSand = pick(x.redSand, p.sand);
    p.terracotta[0] = pick(x.terracotta[0], p.sandstone);
    for (usize i = 1; i < 4; ++i)
        p.terracotta[i] = pick(x.terracotta[i], p.terracotta[0]);
    p.copperOre = pick(x.copperOre, p.stone);
    p.azuriteOre = pick(x.azuriteOre, p.deepstone);
    p.jadeOre = pick(x.jadeOre, p.stone);
    return p;
}

} // namespace detail
} // namespace dc::worldgen
