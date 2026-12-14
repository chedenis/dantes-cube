#include "explore_hud.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <numbers>

#include "dc/creatures/catalog.hpp"
#include "dc/items/inventory.hpp"
#include "dc/world/fluid.hpp"
#include "inventory_ui.hpp"

namespace dc::game {
namespace {

using creatures::rgba;
using render::UiQuad;

constexpr f32 kTau = 2.0f * std::numbers::pi_v<f32>;

constexpr u32 kParchment = rgba(233, 217, 173);
constexpr u32 kParchmentDark = rgba(179, 154, 99);
constexpr u32 kInk = rgba(74, 52, 30);
constexpr u32 kTextColor = rgba(255, 250, 235);
constexpr u32 kNeedleRed = rgba(214, 69, 61);
constexpr u32 kNeedlePale = rgba(127, 135, 150);

u32 mulColor(u32 c, f32 k) {
    auto ch = [&](u32 shift) {
        return static_cast<u32>(std::clamp(static_cast<f32>((c >> shift) & 0xFFu) * k, 0.0f, 255.0f)) << shift;
    };
    return ch(0) | ch(8) | ch(16) | (c & 0xFF000000u);
}

u32 lerpColor(u32 a, u32 b, f32 t) {
    auto ch = [&](u32 shift) {
        const f32 x = static_cast<f32>((a >> shift) & 0xFFu), y = static_cast<f32>((b >> shift) & 0xFFu);
        return static_cast<u32>(std::clamp(x + (y - x) * t, 0.0f, 255.0f)) << shift;
    };
    return ch(0) | ch(8) | ch(16) | ch(24);
}

UiQuad rect(vec2 lo, vec2 hi, u32 color) {
    UiQuad q;
    q.pos = {vec2(lo.x, lo.y), vec2(hi.x, lo.y), vec2(hi.x, hi.y), vec2(lo.x, hi.y)};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = color;
    return q;
}

UiQuad poly(vec2 a, vec2 b, vec2 c, vec2 d, u32 color) {
    UiQuad q;
    q.pos = {a, b, c, d};
    q.uv = {vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 1)};
    q.color = color;
    return q;
}

// Screen direction for an angle clockwise from straight up.
vec2 dirOf(f32 angle) { return {std::sin(angle), -std::cos(angle)}; }

// A disc of wedges; colorAt(angle of the wedge's middle) picks each colour.
template <class Fn> void disc(std::vector<UiQuad>& out, vec2 c, f32 r, u32 segments, Fn&& colorAt) {
    for (u32 k = 0; k < segments; ++k) {
        const f32 a0 = kTau * static_cast<f32>(k) / static_cast<f32>(segments);
        const f32 a1 = kTau * static_cast<f32>(k + 1) / static_cast<f32>(segments);
        const vec2 p0 = c + dirOf(a0) * r, p1 = c + dirOf(a1) * r;
        out.push_back(poly(c, p0, p1, p1, colorAt(0.5f * (a0 + a1))));
    }
}
void disc(std::vector<UiQuad>& out, vec2 c, f32 r, u32 segments, u32 color) {
    disc(out, c, r, segments, [&](f32) { return color; });
}

// A kite (needle half, arrow): tip at `angle`, length `len`, half width `w`.
void kite(std::vector<UiQuad>& out, vec2 c, f32 angle, f32 len, f32 w, f32 back, u32 color) {
    const vec2 f = dirOf(angle), r(-f.y, f.x);
    out.push_back(poly(c + f * len, c + r * w, c - f * back, c - r * w, color));
}

void centredText(std::vector<UiQuad>& out, vec2 centreTop, std::string_view text, f32 scale, u32 color) {
    appendText(out, vec2(std::floor(centreTop.x - textWidth(text, scale) * 0.5f), std::floor(centreTop.y)), text, scale,
               color);
}

// Greyscale (biome-tinted) layers get the texture set's default tints
// (palette.json "tints": in game out = texel * tint / 153), so the map's
// grass and leaves read like the meadow around spawn.
u32 tintFor(const std::string& n) {
    auto scaled = [](u32 r, u32 g, u32 b) {
        auto k = [](u32 v) { return static_cast<u8>(std::min(255u, v * 255u / 153u)); };
        return rgba(k(r), k(g), k(b));
    };
    if (n.starts_with("grass_top") || n == "tall_grass" || n == "fern")
        return scaled(0x65, 0xb6, 0x2c);
    if (n == "birch_leaves")
        return scaled(0x62, 0xa2, 0x3a);
    if (n == "pine_needles")
        return scaled(0x33, 0x86, 0x58);
    if (n == "oak_leaves" || n == "jungle_leaves" || n == "acacia_leaves" || n == "dark_oak_leaves" || n == "vines")
        return scaled(0x4d, 0x9a, 0x25);
    return rgba(255, 255, 255);
}

// Sky colour of the clock face at a time of day.
u32 skyAt(f32 t) {
    t -= std::floor(t);
    constexpr u32 day = rgba(143, 208, 245), night = rgba(43, 58, 115), dusk = rgba(240, 160, 96);
    auto band = [](f32 x, f32 centre, f32 half) { return std::clamp(1.0f - std::abs(x - centre) / half, 0.0f, 1.0f); };
    const f32 twilight = std::max({band(t, 0.0f, 0.05f), band(t, 1.0f, 0.05f), band(t, 0.5f, 0.05f)});
    const u32 base = t < 0.5f ? day : night;
    return lerpColor(base, dusk, twilight);
}

struct Viewport {
    vec2 lo, size;
    f32 u;
    vec2 barLo;
    f32 barW;
};

Viewport viewportOf(uvec2 fb, const render::Viewport& v) {
    Viewport p;
    p.lo = vec2(std::floor(v.x * static_cast<f32>(fb.x)), std::floor(v.y * static_cast<f32>(fb.y)));
    p.size = vec2(std::floor(v.width * static_cast<f32>(fb.x)), std::floor(v.height * static_cast<f32>(fb.y)));
    p.u = static_cast<f32>(InventoryUi::scaleFor(uvec2(p.size)));
    // Same hotbar placement as InventoryUi (20u slots, 2u gaps, 4u from the bottom).
    const f32 slots = static_cast<f32>(items::kHotbarSlots);
    p.barW = slots * 20.0f * p.u + (slots - 1.0f) * 2.0f * p.u;
    p.barLo = vec2(p.lo.x + std::floor((p.size.x - p.barW) * 0.5f), p.lo.y + p.size.y - 24.0f * p.u);
    return p;
}

// The dial sits above the right end of the hotbar (the hearts take the
// left end, the hand holding the item the bottom right corner).
std::pair<vec2, f32> dialPlace(const Viewport& vp) {
    const f32 r = 16.0f * vp.u;
    return {vec2(vp.barLo.x + vp.barW - r - 2.0f * vp.u, vp.barLo.y - r - 6.0f * vp.u), r};
}

f32 textScale(const Viewport& vp) { return std::max(1.0f, std::floor(vp.u * 0.75f)); }

void compassDial(std::vector<UiQuad>& out, const Viewport& vp, const ExplorePlayer& p) {
    auto [c, r] = dialPlace(vp);
    disc(out, c + vec2(vp.u), r + vp.u, 24, rgba(20, 16, 12, 160)); // shadow
    disc(out, c, r + vp.u, 24, rgba(91, 95, 107));
    disc(out, c, r, 24, rgba(154, 160, 173));
    disc(out, c, r - 2.0f * vp.u, 24, rgba(242, 236, 220));
    for (u32 k = 0; k < 4; ++k) {
        const vec2 d = dirOf(kTau * 0.25f * static_cast<f32>(k));
        const vec2 n(-d.y, d.x);
        const vec2 a = c + d * (r - 6.0f * vp.u), b = c + d * (r - 3.0f * vp.u);
        out.push_back(poly(a - n * (0.5f * vp.u), b - n * (0.5f * vp.u), b + n * (0.5f * vp.u), a + n * (0.5f * vp.u),
                           rgba(107, 100, 85)));
    }
    const vec2 fwd = p.view ? viewForward(*p.view) : vec2(0.0f, -1.0f);
    const vec3 pos = p.view ? p.view->position : vec3(0.0f);
    f32 angle = 0.0f;
    std::string label = "No home";
    if (p.status.hasHome) {
        const vec3 target = vec3(p.status.home) + vec3(0.5f, 0.0f, 0.5f);
        angle = compassAngle(pos, fwd, target);
        const f32 dist = glm::length(vec2(target.x - pos.x, target.z - pos.z));
        label = std::string(p.status.homeIsBed ? "Bed " : "Spawn ") + std::to_string(static_cast<i32>(dist)) + " m";
    } else {
        angle = std::sin(static_cast<f32>(pos.x + pos.z)) * 3.0f; // no home known: the needle wanders
    }
    const f32 len = r - 4.0f * vp.u, w = 2.2f * vp.u;
    kite(out, c, angle + std::numbers::pi_v<f32>, len, w, 0.0f, kNeedlePale);
    kite(out, c, angle, len, w, 0.0f, kNeedleRed);
    disc(out, c, 1.5f * vp.u, 8, rgba(185, 154, 78));
    const f32 ts = textScale(vp);
    centredText(out, c - vec2(0.0f, r + 12.0f * ts), label, ts, kTextColor);
}

void clockDial(std::vector<UiQuad>& out, const Viewport& vp, const ExplorePlayer& p) {
    auto [c, r] = dialPlace(vp);
    const f32 tod = p.view ? p.view->timeOfDay : -1.0f;
    const f32 now = tod < 0.0f ? 0.3f : tod; // no cycle: the fixed afternoon
    disc(out, c + vec2(vp.u), r + vp.u, 24, rgba(20, 16, 12, 160));
    disc(out, c, r + vp.u, 24, rgba(138, 90, 20));
    disc(out, c, r, 24, rgba(217, 165, 49));
    // The face: clockwise from the top, later and later in the day.
    disc(out, c, r - 2.0f * vp.u, 32, [&](f32 a) { return skyAt(now + a / kTau); });
    const f32 inner = r - 2.0f * vp.u;
    auto bodyAt = [&](f32 t) { return c + dirOf((t - now) * kTau) * (inner * 0.62f); };
    disc(out, bodyAt(0.25f), 3.2f * vp.u, 12, rgba(255, 216, 74));  // sun at noon
    disc(out, bodyAt(0.75f), 2.6f * vp.u, 12, rgba(243, 241, 230)); // moon at midnight
    // A fixed pointer at the top: "now".
    out.push_back(poly(c + vec2(-2.0f * vp.u, -r - vp.u), c + vec2(2.0f * vp.u, -r - vp.u), c + vec2(0.0f, -r + 4.0f * vp.u),
                       c + vec2(0.0f, -r + 4.0f * vp.u), rgba(138, 90, 20)));
    const f32 ts = textScale(vp);
    centredText(out, c - vec2(0.0f, r + 12.0f * ts), clockText(tod), ts, kTextColor);
}

void spyglassVignette(std::vector<UiQuad>& out, const Viewport& vp, f32 zoom) {
    const f32 k = std::clamp((zoom - 1.0f) / (ExploreHud::kSpyglassZoom - 1.0f), 0.0f, 1.0f);
    if (k <= 0.01f)
        return;
    const vec2 c = vp.lo + vp.size * 0.5f;
    const f32 full = 0.5f * std::hypot(vp.size.x, vp.size.y);
    const f32 r = full + (0.46f * std::min(vp.size.x, vp.size.y) - full) * k; // closes in as it zooms
    const u32 black = rgba(8, 8, 10, static_cast<u8>(255.0f * std::min(1.0f, k * 1.5f)));
    // Horizontal bands: dark trapezoids left and right of the circle, full rows above and below.
    constexpr u32 kBands = 64;
    const f32 top = vp.lo.y, bottom = vp.lo.y + vp.size.y, left = vp.lo.x, right = vp.lo.x + vp.size.x;
    auto halfWidth = [&](f32 y) {
        const f32 dy = y - c.y;
        return dy * dy < r * r ? std::sqrt(r * r - dy * dy) : 0.0f;
    };
    // Rows wholly above and below the circle, then bands across it.
    const f32 capTop = std::max(top, c.y - r), capBottom = std::min(bottom, c.y + r);
    if (capTop > top)
        out.push_back(rect(vec2(left, top), vec2(right, capTop), black));
    if (capBottom < bottom)
        out.push_back(rect(vec2(left, capBottom), vec2(right, bottom), black));
    for (u32 b = 0; b < kBands; ++b) {
        // Even steps of angle round the circle: fine bands near its top and bottom.
        auto bandY = [&](u32 i) {
            const f32 y = c.y - r * std::cos(std::numbers::pi_v<f32> * static_cast<f32>(i) / kBands);
            return std::clamp(y, capTop, capBottom);
        };
        const f32 y0 = bandY(b), y1 = bandY(b + 1);
        if (y1 <= y0)
            continue;
        const f32 h0 = halfWidth(y0), h1 = halfWidth(y1);
        const f32 l0 = std::max(left, c.x - h0), l1 = std::max(left, c.x - h1);
        const f32 r0 = std::min(right, c.x + h0), r1 = std::min(right, c.x + h1);
        out.push_back(poly(vec2(left, y0), vec2(l0, y0), vec2(l1, y1), vec2(left, y1), black));
        out.push_back(poly(vec2(r0, y0), vec2(right, y0), vec2(right, y1), vec2(r1, y1), black));
    }
}

// MapStore::get with the last tile remembered.
struct ColumnReader {
    const world::MapStore& map;
    world::MapTileCoord at{};
    const world::MapTile* tile = nullptr;
    bool valid = false;
    world::MapColumn get(i32 x, i32 z) {
        const world::MapTileCoord c = world::mapTileOf(x, z);
        if (!valid || !(c == at)) {
            at = c;
            tile = map.tile(c);
            valid = true;
        }
        return tile ? tile->columns[world::mapColumnIndex(x, z)] : world::MapColumn{};
    }
};

void mapPanel(std::vector<UiQuad>& out, const Viewport& vp, const ExplorePlayer& p, const world::MapStore& map,
              const MapPalette& palette, i32 scale, u32 cells, ExploreHud::Scratch& scratch) {
    const f32 u = vp.u;
    const f32 size = std::floor(std::min(vp.size.y * 0.55f, vp.size.x * 0.42f));
    // Top right: the hand holding the item and the hearts own the bottom.
    const vec2 lo(vp.lo.x + vp.size.x - size - 6.0f * u, vp.lo.y + 14.0f * u);
    const vec2 hi = lo + vec2(size);
    const f32 border = 3.0f * u;
    out.push_back(rect(lo + vec2(u), hi + vec2(u), rgba(20, 16, 12, 140)));
    out.push_back(rect(lo, hi, kParchmentDark));
    out.push_back(rect(lo + vec2(u), hi - vec2(u), kParchment));
    const vec2 inLo = lo + vec2(border), inSize = vec2(size - 2.0f * border);
    const f32 px = inSize.x / static_cast<f32>(cells);

    const vec3 pos = p.view ? p.view->position : vec3(0.0f);
    // The grid snaps to whole map pixels so the land does not shimmer; the
    // player arrow moves within the centre pixel.
    const i32 half = static_cast<i32>(cells / 2);
    const i32 cx = static_cast<i32>(std::floor(pos.x / static_cast<f32>(scale)));
    const i32 cz = static_cast<i32>(std::floor(pos.z / static_cast<f32>(scale)));
    const i32 x0 = (cx - half) * scale, z0 = (cz - half) * scale;

    // Each map pixel once: the row above gives the northern heights. Tile
    // lookups are cached (columns of a row walk through few tiles).
    ColumnReader read{map};
    auto shadeOf = [&](world::MapColumn c, i16 north) {
        MapPixel m;
        if (!c.explored())
            return m;
        m.explored = true;
        m.layer = palette.layer(c.block);
        m.color = mulColor(palette.tint(c.block), palette.fluid(c.block) ? 0.86f : mapShade(c.height, north));
        return m;
    };
    scratch.north.resize(cells);
    scratch.row.resize(cells);
    for (u32 col = 0; col < cells; ++col)
        scratch.north[col] = read.get(x0 + static_cast<i32>(col) * scale, z0 - scale).height;
    for (u32 row = 0; row < cells; ++row) {
        const i32 z = z0 + static_cast<i32>(row) * scale;
        for (u32 col = 0; col < cells; ++col) {
            const world::MapColumn c = read.get(x0 + static_cast<i32>(col) * scale, z);
            scratch.row[col] = shadeOf(c, scratch.north[col]);
            scratch.north[col] = c.height;
        }
        const f32 y0 = inLo.y + static_cast<f32>(row) * px, y1 = y0 + px;
        u32 col = 0;
        while (col < cells) {
            const MapPixel& m = scratch.row[col];
            u32 end = col + 1;
            while (end < cells && scratch.row[end] == m)
                ++end;
            if (m.explored) {
                UiQuad q = rect(vec2(inLo.x + static_cast<f32>(col) * px, y0), vec2(inLo.x + static_cast<f32>(end) * px, y1),
                                m.color);
                if (m.layer != MapPixel::kSolid) {
                    q.texture = render::UiTexture::Block;
                    q.layer = m.layer;
                    // One spot of the block's top face (its middle), stretched over the run.
                    q.uv = {vec2(0.45f, 0.45f), vec2(0.55f, 0.45f), vec2(0.55f, 0.55f), vec2(0.45f, 0.55f)};
                }
                out.push_back(q);
            }
            col = end;
        }
    }

    // Home: a red square for a bed, a white diamond for the world spawn;
    // pinned to the edge when it is off the map.
    const vec2 centre = inLo + inSize * 0.5f;
    auto toMap = [&](f32 wx, f32 wz) {
        return inLo + vec2((wx - static_cast<f32>(x0)) / static_cast<f32>(scale),
                           (wz - static_cast<f32>(z0)) / static_cast<f32>(scale)) * px;
    };
    if (p.status.hasHome) {
        vec2 h = toMap(static_cast<f32>(p.status.home.x) + 0.5f, static_cast<f32>(p.status.home.z) + 0.5f);
        h = glm::clamp(h, inLo + vec2(3.0f * u), inLo + inSize - vec2(3.0f * u));
        const f32 s = 2.5f * u;
        if (p.status.homeIsBed) {
            out.push_back(rect(h - vec2(s + u * 0.5f), h + vec2(s + u * 0.5f), kInk));
            out.push_back(rect(h - vec2(s), h + vec2(s), kNeedleRed));
        } else {
            out.push_back(poly(h + vec2(0, -s - u), h + vec2(s + u, 0), h + vec2(0, s + u), h + vec2(-s - u, 0), kInk));
            out.push_back(poly(h + vec2(0, -s), h + vec2(s, 0), h + vec2(0, s), h + vec2(-s, 0), rgba(255, 250, 235)));
        }
    }
    // You: an arrow pointing where you look (north is up).
    const vec2 fwd = p.view ? viewForward(*p.view) : vec2(0.0f, -1.0f);
    const f32 heading = std::atan2(fwd.x, -fwd.y);
    const vec2 me = toMap(pos.x, pos.z);
    (void)centre;
    kite(out, me, heading, 5.0f * u, 3.6f * u, 2.0f * u, kInk);
    kite(out, me, heading, 4.0f * u, 2.6f * u, 1.2f * u, rgba(255, 250, 235));
    // North mark and the scale.
    const f32 ts = textScale(vp);
    centredText(out, vec2(lo.x + size * 0.5f, lo.y - 10.0f * ts), "N", ts, kTextColor);
    const std::string scaleText = "1:" + std::to_string(scale);
    appendText(out, vec2(hi.x - textWidth(scaleText, ts) - border, hi.y + 2.0f * ts), scaleText, ts, kTextColor);
}

} // namespace

ExploreTool heldExploreTool(const items::Content& content, const net::InventorySnapshot* inventory, u32 selectedSlot) {
    if (!inventory || selectedSlot >= inventory->slots.size())
        return ExploreTool::None;
    const items::ItemId item = inventory->slots[selectedSlot].item;
    if (item == items::kNoItem || inventory->slots[selectedSlot].count == 0)
        return ExploreTool::None;
    if (item == content.compassItem)
        return ExploreTool::Compass;
    if (item == content.clockItem)
        return ExploreTool::Clock;
    if (item == content.mapItem)
        return ExploreTool::Map;
    if (item == content.spyglassItem)
        return ExploreTool::Spyglass;
    return ExploreTool::None;
}

vec2 viewForward(const render::View& view) {
    // The camera looks down view-space -Z: world forward is minus the third row.
    const vec2 f(-view.viewMatrix[0][2], -view.viewMatrix[2][2]);
    const f32 len = glm::length(f);
    return len > 1e-4f ? f / len : vec2(0.0f, -1.0f);
}

f32 compassAngle(vec3 position, vec2 forward, vec3 target) {
    const vec2 d(target.x - position.x, target.z - position.z);
    if (glm::dot(d, d) < 1e-6f)
        return 0.0f;
    const vec2 right(-forward.y, forward.x);
    return std::atan2(glm::dot(d, right), glm::dot(d, forward));
}

std::string clockText(f32 timeOfDay) {
    if (timeOfDay < 0.0f)
        return "--:--";
    const f32 t = timeOfDay - std::floor(timeOfDay);
    const i32 minutes = static_cast<i32>(std::floor(t * 24.0f * 60.0f)) + 6 * 60; // 0 = sunrise at 06:00
    const i32 m = minutes % (24 * 60);
    char buf[8];
    std::snprintf(buf, sizeof buf, "%02d:%02d", m / 60, m % 60);
    return buf;
}

MapPalette::MapPalette(const world::BlockRegistry& registry) {
    const auto names = registry.textureNames();
    m_layer.resize(registry.size());
    m_tint.resize(registry.size());
    m_fluid.resize(registry.size());
    for (usize b = 0; b < registry.size(); ++b) {
        const auto id = static_cast<world::BlockId>(b);
        const u32 layer = registry.texture(id, world::Face::PosY);
        m_layer[b] = layer;
        m_fluid[b] = registry.fluid(id) != world::Fluid::None;
        if (m_fluid[b]) { // translucent, animated layers: a flat colour reads better
            m_layer[b] = MapPixel::kSolid;
            m_tint[b] = registry.fluid(id) == world::Fluid::Lava ? rgba(255, 147, 30) : rgba(79, 134, 212);
            continue;
        }
        u32 tint = rgba(255, 255, 255);
        if (layer < names.size())
            tint = tintFor(names[layer]);
        m_tint[b] = tint;
    }
}

f32 mapShade(i16 height, i16 north) {
    if (north == world::kMapUnexplored || height == north)
        return 0.86f;
    return height > north ? 1.0f : 0.72f;
}

MapPixel mapPixel(const MapPalette& palette, const world::MapStore& map, i32 x, i32 z, i32 scale) {
    const world::MapColumn c = map.get(x, z);
    MapPixel p;
    if (!c.explored())
        return p;
    p.explored = true;
    p.layer = palette.layer(c.block);
    // Water is shaded flat (it is level), land by the slope toward the north.
    const f32 shade = palette.fluid(c.block) ? 0.86f : mapShade(c.height, map.get(x, z - scale).height);
    p.color = mulColor(palette.tint(c.block), shade);
    return p;
}

void ExploreHud::update(f32 dt, std::span<const ExplorePlayer> players) {
    for (u32 i = 0; i < players.size() && i < m_zoom.size(); ++i) {
        const ExplorePlayer& p = players[i];
        if (p.tool == ExploreTool::Map && p.usePressed && !p.hidden)
            m_scale[i] = (m_scale[i] + 1) % kMapScales;
        const f32 target = p.tool == ExploreTool::Spyglass && p.useDown && !p.hidden ? kSpyglassZoom : 1.0f;
        const f32 k = 1.0f - std::exp(-dt * 14.0f);
        m_zoom[i] += (target - m_zoom[i]) * k;
        if (std::abs(m_zoom[i] - target) < 0.01f)
            m_zoom[i] = target;
    }
    for (usize i = players.size(); i < m_zoom.size(); ++i)
        m_zoom[i] = 1.0f;
}

void ExploreHud::applyZoom(std::span<render::View> views) const {
    for (u32 i = 0; i < views.size() && i < m_zoom.size(); ++i) {
        views[i].projMatrix[0][0] *= m_zoom[i];
        views[i].projMatrix[1][1] *= m_zoom[i];
    }
}

void ExploreHud::scaleLook(std::span<platform::InputSnapshot> inputs) const {
    for (u32 i = 0; i < inputs.size() && i < m_zoom.size(); ++i)
        inputs[i].look /= m_zoom[i];
}

void ExploreHud::build(uvec2 fb, std::span<const ExplorePlayer> players, const world::MapStore& map,
                       const MapPalette& palette, std::vector<UiQuad>& out) const {
    const auto n = static_cast<u32>(players.size());
    const std::vector<render::Viewport> layout = render::splitScreenLayout(n);
    for (u32 i = 0; i < n && i < layout.size(); ++i) {
        const ExplorePlayer& p = players[i];
        const Viewport vp = viewportOf(fb, layout[i]);
        if (i < m_zoom.size())
            spyglassVignette(out, vp, m_zoom[i]);
        if (p.hidden)
            continue;
        switch (p.tool) {
        case ExploreTool::Compass: compassDial(out, vp, p); break;
        case ExploreTool::Clock: clockDial(out, vp, p); break;
        case ExploreTool::Map: mapPanel(out, vp, p, map, palette, mapScale(i), n > 1 ? 64u : 128u, m_scratch); break;
        case ExploreTool::Spyglass:
        case ExploreTool::None: break;
        }
    }
}

} // namespace dc::game
