#pragma once
// Exploration items on the HUD (workstream P, docs/exploration.md), per local
// player and inside each split-screen viewport, drawn with UI quads while the
// item is in the selected hotbar slot:
//
//   * Compass: a dial right of the hotbar whose needle points at the
//     player's home (their bed, else the world spawn), turning as they turn,
//     with the distance under it.
//   * Clock: a dial whose face turns with the day: the sky colour of the
//     hour sits at the top, the sun and moon go round; the time under it.
//   * Map: a parchment map at the right of the view, north up, centred on
//     the player (an arrow), from the shared world map the server sends.
//     Use (Action::Place) cycles the scale: 1, 2, 4 and 8 blocks a pixel.
//   * Spyglass: holding Use zooms the view in (a quarter of the field of
//     view, eased) with a round vignette, and slows looking around to match.

#include <array>
#include <span>
#include <string>
#include <vector>

#include "dc/client/client.hpp"
#include "dc/core/types.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/platform/input.hpp"
#include "dc/render/ui.hpp"
#include "dc/render/view.hpp"
#include "dc/world/block.hpp"
#include "dc/world/map.hpp"

namespace dc::game {

enum class ExploreTool : u8 { None = 0, Compass, Clock, Map, Spyglass };

// The exploration item in the selected hotbar slot, if any.
ExploreTool heldExploreTool(const items::Content& content, const net::InventorySnapshot* inventory, u32 selectedSlot);

// Camera heading on the ground plane (unit x, z) from a view matrix.
vec2 viewForward(const render::View& view);
// Angle (radians, clockwise on screen) from straight ahead to `target` seen
// from `position` looking along `forward` (viewForward). 0 when on top of it.
f32 compassAngle(vec3 position, vec2 forward, vec3 target);
// "06:00" at sunrise (time of day 0), "12:00" at noon (0.25), "18:00" at
// sunset (0.5), "00:00" at midnight (0.75); "--:--" with no day cycle (< 0).
std::string clockText(f32 timeOfDay);

// What the map shows for one column: a block texture layer (top face) and
// a tint (sRGB RGBA8) with the height shading, or nothing (unexplored).
// Fluids are a flat colour (layer kSolid).
struct MapPixel {
    static constexpr u32 kSolid = ~0u; // layer: a flat colour (fluids)
    bool explored = false;
    u32 layer = 0;
    u32 color = 0xFFFFFFFFu;
    bool operator==(const MapPixel&) const = default;
};

// Per block: the top-face texture layer and its tint, like the inventory
// icons (greyscale grass, leaves and water get a fixed colour).
class MapPalette {
public:
    explicit MapPalette(const world::BlockRegistry& registry);
    u32 layer(world::BlockId b) const { return b < m_layer.size() ? m_layer[b] : 0u; }
    u32 tint(world::BlockId b) const { return b < m_tint.size() ? m_tint[b] : 0xFFFFFFFFu; }
    bool fluid(world::BlockId b) const { return b < m_fluid.size() && m_fluid[b]; }

private:
    std::vector<u32> m_layer, m_tint;
    std::vector<bool> m_fluid;
};

// Shade for a column at `height` whose northern neighbour (one map pixel up)
// is at `north`: higher is lighter, lower darker, level (or unknown) between.
f32 mapShade(i16 height, i16 north);
// The map pixel of column (x, z) at `scale` blocks a pixel (the north
// neighbour is `scale` blocks to -Z).
MapPixel mapPixel(const MapPalette& palette, const world::MapStore& map, i32 x, i32 z, i32 scale = 1);

struct ExplorePlayer {
    ExploreTool tool = ExploreTool::None;
    const render::View* view = nullptr; // the player's view this frame
    client::PlayerStatus status;
    bool usePressed = false; // Action::Place went down this frame
    bool useDown = false;    // Action::Place is held
    bool hidden = false;     // a screen (inventory, sign editor) is open
};

class ExploreHud {
public:
    static constexpr u32 kMapScales = 4; // 1, 2, 4, 8 blocks a map pixel
    static constexpr f32 kSpyglassZoom = 4.0f;

    // Map scale cycling and the spyglass ease, once per frame.
    void update(f32 dt, std::span<const ExplorePlayer> players);
    // How much player `local`'s view is zoomed (1 = not at all).
    f32 zoom(u32 local) const { return local < m_zoom.size() ? m_zoom[local] : 1.0f; }
    // Narrows each view's field of view by its player's zoom.
    void applyZoom(std::span<render::View> views) const;
    // Slows looking around while zoomed (call on the inputs before Client::frame).
    void scaleLook(std::span<platform::InputSnapshot> inputs) const;
    // Blocks per map pixel for player `local`.
    i32 mapScale(u32 local) const { return 1 << (local < m_scale.size() ? m_scale[local] : 0u); }

    void build(uvec2 framebuffer, std::span<const ExplorePlayer> players, const world::MapStore& map,
               const MapPalette& palette, std::vector<render::UiQuad>& out) const;

    // Reused between frames (no allocation per frame once warm).
    struct Scratch {
        std::vector<i16> north;
        std::vector<MapPixel> row;
    };

private:
    mutable Scratch m_scratch;
    std::array<f32, 4> m_zoom{1.0f, 1.0f, 1.0f, 1.0f};
    std::array<u32, 4> m_scale{};
};

} // namespace dc::game
