#include "biome_blocks.hpp"

namespace dc::game {

using world::BlockDesc;

namespace {

BlockDesc solid(const char* name, f32 hardness) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.hardness = hardness;
    return d;
}

// A block whose top (and bottom) differ from its sides.
BlockDesc capped(const char* name, const char* side, const char* top, const char* bottom, f32 hardness) {
    BlockDesc d = solid(name, hardness);
    d.faceTextures = {side, side, top, bottom, side, side};
    return d;
}

BlockDesc plant(const char* name) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.solid = false;
    d.opaque = false;
    d.hardness = 0.0f;
    d.shape = world::BlockShape::Cross;
    d.cutout = true;
    return d;
}

} // namespace

BiomeBlocks registerBiomeBlocks(world::BlockRegistry& r) {
    auto add = [&](const BlockDesc& d) {
        const world::BlockId id = r.add(d);
        return id != world::kInvalidBlock ? id : r.find(d.name).value_or(world::kInvalidBlock);
    };
    BiomeBlocks b;
    b.snow = add(solid("snow", 0.3f));
    b.snowyGrass = add(capped("snowy_grass", "snowy_grass_side", "snow", "dirt", 0.6f));
    b.podzol = add(capped("podzol", "podzol_side", "podzol_top", "dirt", 0.5f));
    b.mud = add(solid("mud", 0.5f));
    b.redSand = add(solid("red_sand", 0.5f));
    b.redSandstone = add(solid("red_sandstone", 0.8f));
    b.terracotta = add(solid("terracotta", 1.25f));
    b.orangeTerracotta = add(solid("orange_terracotta", 1.25f));
    b.whiteTerracotta = add(solid("white_terracotta", 1.25f));
    b.brownTerracotta = add(solid("brown_terracotta", 1.25f));

    auto wood = [&](const std::string& n) {
        BiomeWood w;
        const std::string log = n + "_log", top = n + "_log_top", planks = n + "_planks", leaves = n + "_leaves";
        BlockDesc l = solid(log.c_str(), 2.0f);
        l.faceTextures = {log, log, top, top, log, log};
        w.log = add(l);
        w.planks = add(solid(planks.c_str(), 2.0f));
        // Opaque ("fast leaves") like oak and pine until cube cutouts are meshed.
        BlockDesc f = solid(leaves.c_str(), 0.3f);
        f.opaque = true;
        w.leaves = add(f);
        return w;
    };
    b.birch = wood("birch");
    b.jungle = wood("jungle");
    b.acacia = wood("acacia");
    b.darkOak = wood("dark_oak");
    b.cherry = wood("cherry");

    b.cactus = add(capped("cactus", "cactus_side", "cactus_top", "cactus_top", 0.4f));
    b.deadBush = add(plant("dead_bush"));
    b.dryGrass = add(plant("dry_grass"));
    b.fern = add(plant("fern"));
    b.pinkPetals = add(plant("pink_petals"));
    b.allium = add(plant("allium"));
    b.cornflower = add(plant("cornflower"));
    BlockDesc bamboo = plant("bamboo");
    bamboo.hardness = 0.2f;
    b.bamboo = add(bamboo);
    return b;
}

} // namespace dc::game
