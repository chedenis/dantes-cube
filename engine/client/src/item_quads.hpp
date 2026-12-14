#pragma once
// World quads the client draws itself (render::WorldQuad): item pickups lying
// in the world. Cracks and break particles are in block_effects.hpp.
#include <string>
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

// Item icons live in the block texture array after the registry's layers:
// one layer per item that is not a block, named after the item, in item id
// order (items whose name is already a registry texture reuse that layer).
// Pass itemTextureNames() to Renderer::loadBlockTextures so the layers exist.
// game/client/inventory_ui.cpp keeps the same rule for the HUD icons.
std::vector<std::string> itemTextureNames(const world::BlockRegistry& registry, const items::Content* content);

// Texture layer for an item that is not a block (see itemTextureNames()), or -1.
i32 itemTextureLayer(const world::BlockRegistry& registry, const items::Content& content, items::ItemId item);

} // namespace dc::client
