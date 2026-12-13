#include "town_blocks.hpp"

namespace dc::game {

using world::BlockDesc;

namespace {

BlockDesc solid(const char* name, f32 hardness) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.hardness = hardness;
    return d;
}

// `side` on the four sides, `top` on top and `bottom` underneath.
BlockDesc capped(const char* name, const char* side, const char* top, const char* bottom, f32 hardness) {
    BlockDesc d = solid(name, hardness);
    d.faceTextures = {side, side, top, bottom, side, side};
    return d;
}

// Texture with see-through texels: neighbours keep their faces.
BlockDesc cutout(const char* name, f32 hardness, u8 light = 0) {
    BlockDesc d = solid(name, hardness);
    d.opaque = false;
    d.lightEmission = light;
    return d;
}

} // namespace

TownBlocks registerTownBlocks(world::BlockRegistry& r) {
    TownBlocks b;
    b.stoneBricks = r.add(solid("stone_bricks", 2.0f));
    b.mossyStoneBricks = r.add(solid("mossy_stone_bricks", 2.0f));
    b.crackedStoneBricks = r.add(solid("cracked_stone_bricks", 1.8f));
    b.sandstone = r.add(solid("sandstone", 1.2f));
    b.plaster = r.add(solid("plaster", 1.0f));
    b.timberFrame = r.add(solid("timber_frame", 1.5f));
    b.timberFrameCross = r.add(solid("timber_frame_cross", 1.5f));
    b.flagstones = r.add(solid("flagstones", 2.0f));
    b.cobbledRoad = r.add(solid("cobbled_road", 2.0f));
    b.dirtPath = r.add(capped("dirt_path", "dirt", "dirt_path_top", "dirt", 0.6f));
    b.farmland = r.add(capped("farmland", "dirt", "farmland_top", "dirt", 0.6f));
    b.thatch = r.add(solid("thatch", 0.5f));
    b.clayTiles = r.add(solid("clay_tiles", 1.5f));
    b.woodShingles = r.add(solid("wood_shingles", 1.5f));
    b.slateTiles = r.add(solid("slate_tiles", 2.0f));
    b.blackwoodLog = r.add(capped("blackwood_log", "blackwood_log", "blackwood_log_top", "blackwood_log_top", 2.5f));
    b.blackwoodPlanks = r.add(solid("blackwood_planks", 2.5f));
    b.stainedPlanks = r.add(solid("stained_planks", 2.0f));
    b.glass = r.add(cutout("glass", 0.3f));
    b.ironBars = r.add(cutout("iron_bars", 5.0f));
    b.lantern = r.add(cutout("lantern", 0.5f, 14));
    b.soulLantern = r.add(cutout("soul_lantern", 0.5f, 9));
    BlockDesc torch = cutout("torch", 0.0f, 14);
    torch.solid = false;
    b.torch = r.add(torch);
    b.hayBale = r.add(capped("hay_bale", "hay_bale", "hay_bale_top", "hay_bale_top", 0.5f));
    b.barrel = r.add(capped("barrel", "barrel", "barrel_top", "barrel_top", 2.0f));
    b.crate = r.add(solid("crate", 2.0f));
    b.bell = r.add(cutout("bell", 3.0f));
    b.clothRed = r.add(solid("cloth_red", 0.8f));
    b.clothBlue = r.add(solid("cloth_blue", 0.8f));
    b.clothWhite = r.add(solid("cloth_white", 0.8f));
    return b;
}

} // namespace dc::game
