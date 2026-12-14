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
    b.stoneBricks = r.add(solid("stone_bricks", 2.25f));
    b.mossyStoneBricks = r.add(solid("mossy_stone_bricks", 2.25f));
    b.crackedStoneBricks = r.add(solid("cracked_stone_bricks", 2.25f));
    b.sandstone = r.add(solid("sandstone", 1.2f));
    b.plaster = r.add(solid("plaster", 1.5f));
    b.timberFrame = r.add(solid("timber_frame", 3.0f));
    b.timberFrameCross = r.add(solid("timber_frame_cross", 3.0f));
    b.flagstones = r.add(solid("flagstones", 3.0f));
    b.cobbledRoad = r.add(solid("cobbled_road", 3.0f));
    b.dirtPath = r.add(capped("dirt_path", "dirt", "dirt_path_top", "dirt", 0.9f));
    b.farmland = r.add(capped("farmland", "dirt", "farmland_top", "dirt", 0.9f));
    b.thatch = r.add(solid("thatch", 0.75f));
    b.clayTiles = r.add(solid("clay_tiles", 2.25f));
    b.woodShingles = r.add(solid("wood_shingles", 3.0f));
    b.slateTiles = r.add(solid("slate_tiles", 4.5f));
    b.blackwoodLog = r.add(capped("blackwood_log", "blackwood_log", "blackwood_log_top", "blackwood_log_top", 3.75f));
    b.blackwoodPlanks = r.add(solid("blackwood_planks", 3.75f));
    b.stainedPlanks = r.add(solid("stained_planks", 3.0f));
    b.glass = r.add(cutout("glass", 0.45f));
    b.ironBars = r.add(cutout("iron_bars", 7.5f));
    b.lantern = r.add(cutout("lantern", 5.25f, 14));
    b.soulLantern = r.add(cutout("soul_lantern", 5.25f, 9));
    BlockDesc torch = cutout("torch", 0.0f, 14);
    torch.solid = false;
    b.torch = r.add(torch);
    b.hayBale = r.add(capped("hay_bale", "hay_bale", "hay_bale_top", "hay_bale_top", 0.75f));
    b.barrel = r.add(capped("barrel", "barrel", "barrel_top", "barrel_top", 3.75f));
    b.crate = r.add(solid("crate", 3.75f));
    b.bell = r.add(cutout("bell", 7.5f));
    b.clothRed = r.add(solid("cloth_red", 1.2f));
    b.clothBlue = r.add(solid("cloth_blue", 1.2f));
    b.clothWhite = r.add(solid("cloth_white", 1.2f));
    return b;
}

} // namespace dc::game
