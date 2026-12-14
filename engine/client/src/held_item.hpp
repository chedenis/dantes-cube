#pragma once
// The item a player holds, drawn in their hand, and its swing.
//
// Shared by mining tools and weapons: one way to draw a held item and one
// swing, driven by the replicated swing counter (net::EntityState::anim, low
// 7 bits) for other players and predicted locally for our own.
//
// Items are drawn as world quads (render::WorldQuad), so they reuse the block
// texture array:
//   * block items: a small cube with the block's own faces;
//   * other items with a texture layer named after the item (painted icons):
//     a flat, double-sided card;
//   * other items without art yet: an extruded 16x16 pixel sprite in solid
//     colours (heldItemSprite()), coloured by material. Tools and weapons get
//     a shape from their tool type or name; anything else is a plain tile.
//
// Item space: metres, the grip at the origin, the sprite in the XY plane
// (x right, y up, seen from +Z), the handle running from the bottom left to
// the head at the top right like a classic item icon.

#include <array>
#include <optional>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/render/ui.hpp"
#include "dc/world/block.hpp"

namespace dc::client {

inline constexpr u32 kSpriteSize = 16;
inline constexpr f32 kSwingSeconds = 0.28f;

// 16 rows of 16 characters, top row first: '.' empty, 'h' handle, 'm' the
// material colour, 'd' the material colour darkened (edges, shading),
// 'l' the material colour lightened (highlights), 's' string (bows),
// 'r' red (shear handles).
using SpritePattern = std::array<std::string_view, kSpriteSize>;

struct HeldSprite {
    const SpritePattern* pattern = nullptr; // nullptr: no sprite (plain tile)
    u32 material = 0xFFB0B0B0u;             // RGBA8, R in the low byte
};

// The placeholder sprite for an item without art: shape from the tool type
// (pickaxe, shovel, axe, hoe, shears) or the name ("_sword", "_bow", ...),
// colour from the material prefix of the name (wooden_, stone_, iron_,
// golden_, garnet_, hellfire_). No pattern for plain materials.
HeldSprite heldItemSprite(const items::ItemDesc& item);

// RGBA8 of one sprite character for the given material; 0 (clear) for '.'.
// tools/item_icons paints the inventory icons from the same sprites.
u32 heldSpritePixel(char c, u32 material);

// What to draw: a block (creative hotbar) or an item (survival).
struct HeldThing {
    items::ItemId item = items::kNoItem;
    world::BlockId block = world::kInvalidBlock; // used when item is kNoItem
    bool empty() const { return item == items::kNoItem && block == world::kInvalidBlock; }
};

// Appends the quads for `thing` with item space mapped to the world by
// `itemToWorld`. `size` is the item's height in metres (a sprite's 16 pixels;
// a block's edge is half of it). Nothing for an empty hand.
void appendHeldItem(std::vector<render::WorldQuad>& out, const items::Content* content,
                    const world::BlockRegistry& registry, HeldThing thing, const mat4& itemToWorld, f32 size,
                    u32 viewMask);

// 0..1 progress through a swing -> the swing's arc: 0 at rest, rising to 1 at
// the bottom of the chop and back.
f32 swingCurve(f32 progress);

// First person: item space -> world for an item held at the bottom right of
// the view. `swing` 0..1 progress (or < 0 for none); `bob` the walk phase.
mat4 firstPersonHeldTransform(vec3 eye, f32 yaw, f32 pitch, f32 swing, f32 walkPhase, f32 walkAmount,
                              bool isBlock);

// First person, drawing a bow: raised to the middle of the view, stave
// upright and nearly edge-on, pulled closer as `draw` goes 0..1.
mat4 firstPersonBowTransform(vec3 eye, f32 yaw, f32 pitch, f32 draw);

// Third person: item space -> world for the avatar's right hand. `feet` and
// `yaw` as the avatar is posed; `height` the avatar's height.
mat4 thirdPersonHeldTransform(vec3 feet, f32 yaw, f32 height, f32 swing, bool isBlock);

// Tracks swings per player: a change in the replicated counter starts one
// swing; local players start their own. progress() is < 0 between swings.
class SwingTracker {
public:
    // Remote player: their replicated anim byte this frame.
    void observe(u32 owner, u8 anim);
    // Local player: start a swing now (a mining hit, a click). Ignored while
    // a swing is under way unless `restart`.
    void start(u32 owner, bool restart = false);
    void update(f32 dt);
    f32 progress(u32 owner) const;
    void forget(u32 owner) { m_state.erase(owner); }

private:
    struct State {
        u8 lastCounter = 0;
        bool seen = false;
        f32 t = -1.0f; // seconds into the current swing, < 0 = none
    };
    std::unordered_map<u32, State> m_state;
};

} // namespace dc::client
