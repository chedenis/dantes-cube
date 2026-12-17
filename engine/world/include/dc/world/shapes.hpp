#pragma once
// Non-cube block shapes (frozen interface): the boxes a shape is made of, used
// by the mesher, player collision and worldgen, and the orientation variants
// of stairs, slabs and ladders.
//
// Orientation lives in the block id: each facing / half is its own BlockId
// (palette chunks make that free), registered together as one family:
//   <name>            facing North, bottom  (the family block, i.e. the item)
//   <name>_east, <name>_south, <name>_west
//   <name>_top, <name>_east_top, ...        (stairs and slabs only)
// Slabs only have <name> and <name>_top; fences and plants have one id.
// Signs (shape Sign) register four standing facings and four wall-mounted
// ones (shape WallSign): <name>, <name>_east, ..., <name>_wall,
// <name>_east_wall, ...; all of them have <name> as their family.

#include <array>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/physics.hpp"

namespace dc::world {

inline constexpr u32 kMaxShapeBoxes = 9; // fence: post + two rails per side

// Boxes in voxel-local metres, each inside [0, 1]^3, on a 1/8 m grid.
struct ShapeBoxes {
    std::array<Aabb, kMaxShapeBoxes> boxes{};
    u32 count = 0;
};

// Fence rail bits: which horizontal neighbours a fence joins.
enum FenceLink : u8 { kLinkPosX = 1, kLinkNegX = 2, kLinkPosZ = 4, kLinkNegZ = 8 };
// Wires use the FenceLink bits for strips along the floor toward a side, plus
// these for a strip climbing the wall on that side (to a wire one block up).
// dc/world/circuits.hpp computes them (wireLinks).
enum WireLink : u8 { kWireUpPosX = 16, kWireUpNegX = 32, kWireUpPosZ = 64, kWireUpNegZ = 128 };

// Render boxes of a block (collision = false) or its collision boxes (at most
// 5, see VoxelCollision). Cube = the unit box, Cross = none. `links` only
// matters for fences, whose collision rails are full height so players cannot
// squeeze between posts, and wires (FenceLink | WireLink bits).
ShapeBoxes shapeBoxes(const BlockInfo& info, u8 links = 0, bool collision = false);

// True if a fence next to `neighbor` draws a rail to it (fences and solid cubes).
bool fenceLinksTo(const BlockRegistry& registry, BlockId neighbor);

// Registers `base` (shape Stairs, Slab, Ladder or Sign; Fence and Cross are
// added as one id) and all its orientation variants. Returns the family id, or
// kInvalidBlock if base.name is taken.
BlockId addShapedFamily(BlockRegistry& registry, const BlockDesc& base);

// The family member with this facing / half, or kInvalidBlock. For signs
// `top` picks the wall-mounted variant.
BlockId shapedVariant(const BlockRegistry& registry, BlockId family, Facing facing, bool top = false);

// Nearest horizontal facing to a yaw (yaw 0 looks down -Z = North).
Facing facingFromYaw(f32 yaw);

// The id to actually place when a player holding `block` clicks a face with
// normal `hitNormal` while looking along `yaw`: stairs ascend away from the
// player, ladders face the player (or out of the clicked wall), and placing
// against the underside of a block gives a top slab / upside-down stairs.
// Signs: a wall sign out of a clicked side face, else a standing sign facing
// the player.
// Any other block returns itself.
BlockId placementVariant(const BlockRegistry& registry, BlockId block, f32 yaw, ivec3 hitNormal);

} // namespace dc::world
