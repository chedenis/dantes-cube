#pragma once
// World quads the client draws itself (render::WorldQuad): item pickups lying
// in the world and the crack pattern on a block being mined.
#include <vector>

#include "dc/items/content.hpp"
#include "dc/render/ui.hpp"
#include "dc/world/block.hpp"

namespace dc::client {

// A cube of `size` metres centred on `center`, turned `yaw` radians about +Y,
// with the block's own face textures. `viewMask` as in render::WorldQuad.
void appendBlockCube(std::vector<render::WorldQuad>& out, const world::BlockRegistry& registry,
                     world::BlockId block, vec3 center, f32 size, f32 yaw, u32 viewMask = ~0u);

// An item lying in the world: a small spinning block, or for items that are
// not blocks a flat sprite (two crossed quads) from the texture named after
// the item if there is one, else a plain tile.
void appendItemPickup(std::vector<render::WorldQuad>& out, const items::Content& content,
                      const world::BlockRegistry& registry, items::ItemId item, u16 count, vec3 position,
                      f32 time);

// Cracks over every face of `voxel`, `progress` 0..1 (five stages).
void appendCracks(std::vector<render::WorldQuad>& out, ivec3 voxel, f32 progress, u32 viewMask);

// Texture layer for an item that is not a block: the registry texture with
// the item's name, or -1.
i32 itemTextureLayer(const world::BlockRegistry& registry, std::string_view itemName);

} // namespace dc::client
