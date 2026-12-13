#include "surface_blocks.hpp"

namespace dc::game {

using world::BlockDesc;

namespace {

BlockDesc solid(const char* name, f32 hardness) {
    BlockDesc d = BlockDesc::uniform(name, name);
    d.hardness = hardness;
    return d;
}

// Bark on the four sides, end grain on top and bottom.
BlockDesc log(const char* name, const char* top, f32 hardness) {
    BlockDesc d = solid(name, hardness);
    d.faceTextures = {name, name, top, top, name, name};
    return d;
}

BlockDesc foliage(const char* name) {
    BlockDesc d = solid(name, 0.3f);
    d.opaque = false; // see-through holes: meshed per voxel with alpha-tested texels
    d.cutout = true;  // (shaped-block cutout path), neighbours keep their faces
    return d;
}

} // namespace

SurfaceBlocks registerSurfaceBlocks(world::BlockRegistry& r) {
    SurfaceBlocks b;
    b.oakLog = r.add(log("oak_log", "oak_log_top", 2.0f));
    b.oakPlanks = r.add(solid("oak_planks", 2.0f));
    b.oakLeaves = r.add(foliage("oak_leaves"));
    b.pineLog = r.add(log("pine_log", "pine_log_top", 2.0f));
    b.pinePlanks = r.add(solid("pine_planks", 2.0f));
    b.pineNeedles = r.add(foliage("pine_needles"));
    b.gravel = r.add(solid("gravel", 0.6f));
    b.clay = r.add(solid("clay", 0.6f));
    b.cobblestone = r.add(solid("cobblestone", 2.0f));
    b.mossyCobblestone = r.add(solid("mossy_cobblestone", 2.0f));
    return b;
}

} // namespace dc::game
