#include "discovery_blocks.hpp"

namespace dc::game {

using world::BlockDesc;

namespace {

// Hardness is Minecraft's x1.5 (docs/gameplay-plan.md).
BlockDesc solid(const char* name, f32 hardness, u8 light = 0) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.hardness = hardness;
    d.lightEmission = light;
    return d;
}

BlockDesc capped(const char* name, const char* side, const char* top, const char* bottom, f32 hardness) {
    BlockDesc d = solid(name, hardness);
    d.faceTextures = {side, side, top, bottom, side, side};
    return d;
}

BlockDesc cross(const char* name, f32 hardness = 0.0f, u8 light = 0) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.solid = false;
    d.opaque = false;
    d.hardness = hardness;
    d.lightEmission = light;
    d.shape = world::BlockShape::Cross;
    d.cutout = true;
    return d;
}

BlockDesc carpet(const char* name, u8 light = 0) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.shape = world::BlockShape::Carpet;
    d.opaque = false;
    d.cutout = true;
    d.hardness = 0.15f;
    d.lightEmission = light;
    return d;
}

} // namespace

DiscoveryBlocks registerDiscoveryBlocks(world::BlockRegistry& r) {
    auto add = [&](const BlockDesc& d) {
        const world::BlockId id = r.add(d);
        return id != world::kInvalidBlock ? id : r.find(d.name).value_or(world::kInvalidBlock);
    };
    DiscoveryBlocks b;
    // Candy Meadow
    b.candyGrass = add(capped("candy_grass", "candy_grass_side", "candy_grass_top", "dirt", 0.9f));
    b.mintGrass = add(capped("mint_grass", "mint_grass_side", "mint_grass_top", "dirt", 0.9f));
    b.stripedMushroom = add(cross("striped_mushroom"));
    b.candyMushroomBlock = add(solid("candy_mushroom_block", 0.3f));
    b.mushroomStem = add(solid("mushroom_stem", 0.3f));
    b.sugarCrystal = add(solid("sugar_crystal", 1.5f, 6));
    // Painted Mesa
    b.lavenderTerracotta = add(solid("lavender_terracotta", 1.9f));
    b.turquoiseTerracotta = add(solid("turquoise_terracotta", 1.9f));
    // Autumn Hollow: leaves are solid and opaque like every other leaf block.
    b.autumnRedLeaves = add(solid("autumn_red_leaves", 0.3f));
    b.autumnGoldLeaves = add(solid("autumn_gold_leaves", 0.3f));
    b.autumnCopperLeaves = add(solid("autumn_copper_leaves", 0.3f));
    b.leafLitter = add(carpet("leaf_litter"));
    // Glass Dunes: lightning glass is opaque coloured glass.
    b.sunsetSand = add(solid("sunset_sand", 0.75f));
    b.roseGlass = add(solid("rose_glass", 0.45f));
    b.amberGlass = add(solid("amber_glass", 0.45f));
    b.violetGlass = add(solid("violet_glass", 0.45f));
    // Rainbow Falls
    b.travertine = add(solid("travertine", 2.25f));
    b.travertineAqua = add(solid("travertine_aqua", 2.25f));
    b.travertineYellow = add(solid("travertine_yellow", 2.25f));
    b.travertineRust = add(solid("travertine_rust", 2.25f));
    // Geode Pockets: amethyst 1.5 x 1.5, clusters glow like Minecraft's (5).
    b.calcite = add(solid("calcite", 1.15f));
    b.amethystBlock = add(solid("amethyst_block", 2.25f));
    b.citrineBlock = add(solid("citrine_block", 2.25f));
    b.roseQuartzBlock = add(solid("rose_quartz_block", 2.25f));
    b.amethystCluster = add(cross("amethyst_cluster", 2.25f, 5));
    b.citrineCluster = add(cross("citrine_cluster", 2.25f, 5));
    b.roseQuartzCluster = add(cross("rose_quartz_cluster", 2.25f, 5));
    // Glowshroom Grotto
    b.glowMycelium = add(capped("glow_mycelium", "glow_mycelium_side", "glow_mycelium_top", "dirt", 0.9f));
    b.glowshroomBlue = add(cross("glowshroom_blue", 0.0f, 10));
    b.glowshroomMagenta = add(cross("glowshroom_magenta", 0.0f, 10));
    b.glowshroomCapBlue = add(solid("glowshroom_cap_blue", 0.3f, 13));
    b.glowshroomCapMagenta = add(solid("glowshroom_cap_magenta", 0.3f, 13));
    // Crystal Ice Cave
    b.packedIce = add(solid("packed_ice", 0.75f));
    b.bubbleIce = add(solid("bubble_ice", 0.75f));
    b.icicle = add(cross("icicle", 0.3f));
    // Verdigris Vault: weathered copper (Minecraft copper 3 x 1.5).
    b.verdigrisBricks = add(solid("verdigris_bricks", 4.5f));
    b.cutVerdigris = add(solid("cut_verdigris", 4.5f));
    b.verdigrisBlock = add(solid("verdigris_block", 4.5f));
    // Ink Garden
    b.inkstone = add(solid("inkstone", 2.25f));
    b.inkVine = add(cross("ink_vine", 0.3f, 9));
    b.inkPool = add(solid("ink_pool", 0.75f, 3));
    // Bone Orchard
    b.glowMoss = add(carpet("glow_moss", 7));
    // Obsidian Glassworks: glassy obsidian breaks far faster than obsidian.
    b.obsidianGlass = add(solid("obsidian_glass", 7.5f));
    b.moltenGlass = add(solid("molten_glass", 7.5f, 12));
    // Sulfur Flats
    b.sulfurCrust = add(solid("sulfur_crust", 0.9f));
    b.sulfurVent = add(solid("sulfur_vent", 1.5f, 8));
    return b;
}

} // namespace dc::game
