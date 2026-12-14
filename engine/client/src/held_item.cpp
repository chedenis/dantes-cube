#include "held_item.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

#include <glm/gtc/matrix_transform.hpp>

#include "dc/core/profile.hpp"
#include "item_quads.hpp"

namespace dc::client {
namespace {

// Placeholder pixel art, handle at the bottom, head at the top. The grip is
// the middle of the handle ('h') in row kGripRow.
constexpr u32 kGripRow = 12;

constexpr SpritePattern kPickaxe = {
    "................",
    "..dmmmmmmmmmmd..",
    ".dmllllllllllmd.",
    "dmd...dhhd...dmd",
    "dd....dhhd....dd",
    "d......hh......d",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "................",
};

constexpr SpritePattern kAxe = {
    "................",
    ".........dmmd...",
    ".......hdmmmmd..",
    ".......hmmlmmmd.",
    ".......hmmllmmd.",
    ".......hdmmmmd..",
    ".......hh.dmmd..",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "................",
};

constexpr SpritePattern kShovel = {
    "................",
    "......dmmd......",
    ".....dmllmd.....",
    ".....dmllmd.....",
    ".....dmmmmd.....",
    "......dmmd......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "......hhhh......",
    ".......hh.......",
    "................",
};

constexpr SpritePattern kHoe = {
    "................",
    "...dmmmmhh......",
    "...dmlmdhh......",
    "...dd...hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "........hh......",
    "................",
};

constexpr SpritePattern kShears = {
    "................",
    "................",
    "......d..d......",
    ".....dm..md.....",
    ".....dl..ld.....",
    ".....dml.md.....",
    "......dmmd......",
    ".......dd.......",
    "......r..r......",
    ".....r....r.....",
    "....r......r....",
    "....r......r....",
    ".....rr..rr.....",
    "................",
    "................",
    "................",
};

constexpr SpritePattern kSword = {
    ".......dd.......",
    "......dlmd......",
    "......dlmd......",
    "......dlmd......",
    "......dlmd......",
    "......dlmd......",
    "......dlmd......",
    "......dlmd......",
    "......dlmd......",
    "....dddddddd....",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "......dhhd......",
    ".......dd.......",
    "................",
};

// Weapons (combat): war axes are double-bladed, clubs swell to a knobbly
// head, maces carry a flanged iron head, bows are a curved stave and string.
constexpr SpritePattern kWarAxe = {
    "................",
    "..dmd..hh..dmd..",
    ".dmlmddhhddmlmd.",
    "dmllmmmhhmmmllmd",
    "dmllmmmhhmmmllmd",
    "dmllmmmhhmmmllmd",
    ".dmlmddhhddmlmd.",
    "..dmd..hh..dmd..",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "......dhhd......",
    ".......dd.......",
    "................",
};

constexpr SpritePattern kClub = {
    "......dmmd......",
    ".....dmlmmd.....",
    ".....mlmmdm.....",
    ".....dmmmmd.....",
    ".....dmmdmd.....",
    "......mmmm......",
    "......dmmd......",
    "......dmmd......",
    ".......mm.......",
    ".......mm.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......dd.......",
    "................",
};

constexpr SpritePattern kMace = {
    ".......dd.......",
    "....d.dmmd.d....",
    "....dmmllmmd....",
    "...ddmlmmmmdd...",
    "....dmmmmmmd....",
    "....d.dmmd.d....",
    ".......dd.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "......dhhd......",
    ".......dd.......",
    "................",
};

constexpr SpritePattern kBow = {
    "......hh........",
    ".......hh.......",
    "........hh......",
    ".....s...hh.....",
    ".....s....h.....",
    ".....s....hh....",
    ".....s.....h....",
    ".....s.....hd...",
    ".....s.....hd...",
    ".....s.....h....",
    ".....s....hh....",
    ".....s....h.....",
    ".....s...hh.....",
    "........hh......",
    ".......hh.......",
    "......hh........",
};

constexpr SpritePattern kArrowSprite = {
    "................",
    ".......dd.......",
    "......dlld......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "......lhhl......",
    ".....l.hh.l.....",
    ".....l.hh.l.....",
    "................",
    "................",
};

constexpr SpritePattern kStick = {
    "................",
    "................",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    ".......hh.......",
    "................",
    "................",
};

// A feather: grey-white vane on a pale quill, tip at the top right.
constexpr SpritePattern kFeather = {
    "................",
    "............dll.",
    "..........dlmld.",
    ".........dlmmd..",
    "........dlmmd...",
    ".......dlmmd....",
    "......dlmmd.....",
    ".....dlmmd......",
    "....dlmmd.......",
    "...dlmmd........",
    "...dmmd.........",
    "..s.dd..........",
    ".s..............",
    "s...............",
    "................",
    "................",
};

// A lump: ingots, gems, coal and other materials without a shape of their own.
constexpr SpritePattern kLump = {
    "................",
    "................",
    "................",
    "................",
    "................",
    ".....dmmmmd.....",
    "....dmllmmmd....",
    "....dmlmmmmd....",
    "....dmmmmmmd....",
    "....dmmmmmmd....",
    ".....dddddd.....",
    "................",
    "................",
    "................",
    "................",
    "................",
};

constexpr u32 rgb(u32 r, u32 g, u32 b) { return 0xFF000000u | (b << 16) | (g << 8) | r; }
constexpr u32 kHandle = rgb(122, 84, 48);
constexpr u32 kShearHandle = rgb(196, 58, 52);
constexpr u32 kString = rgb(236, 232, 214);

u32 scaleRgb(u32 c, f32 k) {
    const auto ch = [&](u32 shift) {
        return std::min<u32>(255u, static_cast<u32>(static_cast<f32>((c >> shift) & 0xFFu) * k + 0.5f)) << shift;
    };
    return 0xFF000000u | ch(16) | ch(8) | ch(0);
}

bool has(std::string_view s, std::string_view part) { return s.find(part) != std::string_view::npos; }

// Armour pieces, front view.
constexpr SpritePattern kHelmet = {
    "................",
    "................",
    "................",
    ".....dddddd.....",
    "...ddmmllmmdd...",
    "..dmmmllmmmmmd..",
    "..dmmlmmmmmmmd..",
    ".dmmlmmmmmmmmmd.",
    ".dmmmmmmmmmmmmd.",
    ".dmmmddddddmmmd.",
    ".dmmd......dmmd.",
    ".dmmd......dmmd.",
    ".dddd......dddd.",
    "................",
    "................",
    "................",
};
constexpr SpritePattern kChestplate = {
    "................",
    "..dddd....dddd..",
    ".dmmmmd..dmmmmd.",
    ".dmlmmmddmmmmmd.",
    ".dmlmmmmmmmmmmd.",
    "..ddmlmmmmmmdd..",
    "....dmlmmmmd....",
    "....dmlmmmmd....",
    "....dmmmmmmd....",
    "....dmlmmmmd....",
    "....dmmmmmmd....",
    "....dmmmmmmd....",
    "....dddddddd....",
    "................",
    "................",
    "................",
};
constexpr SpritePattern kLeggings = {
    "................",
    "....dddddddd....",
    "....dmlmmmmd....",
    "....dmmmmmmd....",
    "....dmld.dmd....",
    "....dmld.dmd....",
    "....dmld.dmd....",
    "....dmmd.dmd....",
    "....dmld.dmd....",
    "....dmmd.dmd....",
    "....dmmd.dmd....",
    "....dddd.ddd....",
    "................",
    "................",
    "................",
    "................",
};
constexpr SpritePattern kBoots = {
    "................",
    "................",
    "................",
    "................",
    "................",
    "...ddd....ddd...",
    "...dld....dld...",
    "...dmd....dmd...",
    "...dmd....dmd...",
    "...dmmdd..dmmdd.",
    "...dlmmmd.dlmmmd",
    "...ddddddddddddd",
    "................",
    "................",
    "................",
    "................",
};
constexpr SpritePattern kHide = {
    "................",
    "................",
    "................",
    "....dd....dd....",
    "...dmmddddmmd...",
    "...dmllmmmmmd...",
    "....dlmmmmmd....",
    "....dmmmmmmd....",
    "....dmmmmmmd....",
    "...dmmmmmmmmd...",
    "...dmmddddmmd...",
    "....dd....dd....",
    "................",
    "................",
    "................",
    "................",
};

u32 materialColor(std::string_view name) {
    if (has(name, "hellfire")) return rgb(255, 122, 31);
    if (has(name, "rabbit_hide")) return rgb(201, 178, 150);
    if (has(name, "leather")) return rgb(150, 96, 56);
    if (has(name, "garnet")) return rgb(181, 42, 69);
    if (has(name, "gold")) return rgb(245, 197, 66);
    if (has(name, "iron")) return rgb(217, 217, 222);
    if (has(name, "stone")) return rgb(138, 138, 138);
    if (has(name, "wood")) return rgb(176, 128, 74);
    if (has(name, "coal")) return rgb(52, 52, 58);
    if (has(name, "fiber")) return rgb(125, 186, 74);
    if (has(name, "stick")) return kHandle;
    if (has(name, "bone")) return rgb(232, 224, 200);
    if (has(name, "arrow") || has(name, "feather")) return rgb(150, 154, 162);
    return rgb(214, 160, 70); // warm amber, like the plain pickup tile
}

vec3 xf(const mat4& m, vec3 p) { return vec3(m * vec4(p, 1.0f)); }

void pushQuad(std::vector<render::WorldQuad>& out, const mat4& m, std::array<vec3, 4> c, u32 color, u32 mask) {
    render::WorldQuad q;
    for (u32 i = 0; i < 4; ++i)
        q.pos[i] = xf(m, c[i]);
    q.uv = {vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0)};
    q.texture = render::UiTexture::Solid;
    q.color = color;
    q.viewMask = mask;
    out.push_back(q);
}

u32 pixelColor(char c, u32 material) {
    switch (c) {
    case 'h': return kHandle;
    case 'm': return material;
    case 'd': return scaleRgb(material, 0.62f);
    case 'l': return scaleRgb(material, 1.3f);
    case 'r': return kShearHandle;
    case 's': return kString;
    default: return 0;
    }
}

// Extrudes the sprite one pixel thick: a front and back quad per run of equal
// pixels in a row, and side quads wherever a neighbour is empty.
void buildSprite(std::vector<render::WorldQuad>& out, const SpritePattern& pat, u32 material, const mat4& m,
                 f32 size, u32 mask) {
    const f32 px = size / static_cast<f32>(kSpriteSize);
    // Grip: the middle of the handle in kGripRow, or of the whole row if no handle there.
    f32 gx = 0.0f;
    u32 n = 0;
    for (u32 c = 0; c < kSpriteSize; ++c)
        if (pat[kGripRow][c] == 'h') {
            gx += static_cast<f32>(c) + 0.5f;
            ++n;
        }
    if (n == 0)
        for (u32 c = 0; c < kSpriteSize; ++c)
            if (pat[kGripRow][c] != '.') {
                gx += static_cast<f32>(c) + 0.5f;
                ++n;
            }
    gx = n > 0 ? gx / static_cast<f32>(n) : 8.0f;
    const f32 gy = static_cast<f32>(kSpriteSize - 1 - kGripRow) + 0.5f;
    const f32 z0 = -0.5f * px, z1 = 0.5f * px;
    const auto filled = [&](i32 c, i32 r) {
        return c >= 0 && r >= 0 && c < static_cast<i32>(kSpriteSize) && r < static_cast<i32>(kSpriteSize) &&
               pat[static_cast<u32>(r)][static_cast<u32>(c)] != '.';
    };
    for (u32 r = 0; r < kSpriteSize; ++r) {
        const f32 y0 = (static_cast<f32>(kSpriteSize - 1 - r) - gy) * px, y1 = y0 + px;
        for (u32 c = 0; c < kSpriteSize;) {
            const char ch = pat[r][c];
            if (ch == '.') {
                ++c;
                continue;
            }
            u32 e = c;
            while (e < kSpriteSize && pat[r][e] == ch)
                ++e;
            const u32 color = pixelColor(ch, material);
            const f32 x0 = (static_cast<f32>(c) - gx) * px, x1 = (static_cast<f32>(e) - gx) * px;
            pushQuad(out, m, {vec3(x0, y1, z1), vec3(x0, y0, z1), vec3(x1, y0, z1), vec3(x1, y1, z1)}, color, mask);
            pushQuad(out, m, {vec3(x1, y1, z0), vec3(x1, y0, z0), vec3(x0, y0, z0), vec3(x0, y1, z0)}, color, mask);
            if (!filled(static_cast<i32>(c) - 1, static_cast<i32>(r)))
                pushQuad(out, m, {vec3(x0, y1, z0), vec3(x0, y0, z0), vec3(x0, y0, z1), vec3(x0, y1, z1)}, color, mask);
            if (!filled(static_cast<i32>(e), static_cast<i32>(r)))
                pushQuad(out, m, {vec3(x1, y1, z1), vec3(x1, y0, z1), vec3(x1, y0, z0), vec3(x1, y1, z0)}, color, mask);
            // Top and bottom edges, merged over the stretches with an empty neighbour.
            for (i32 dir = -1; dir <= 1; dir += 2) {
                for (u32 a = c; a < e;) {
                    if (filled(static_cast<i32>(a), static_cast<i32>(r) + dir)) {
                        ++a;
                        continue;
                    }
                    u32 b = a;
                    while (b < e && !filled(static_cast<i32>(b), static_cast<i32>(r) + dir))
                        ++b;
                    const f32 xa = (static_cast<f32>(a) - gx) * px, xb = (static_cast<f32>(b) - gx) * px;
                    if (dir < 0) // row above: the top face
                        pushQuad(out, m, {vec3(xa, y1, z0), vec3(xa, y1, z1), vec3(xb, y1, z1), vec3(xb, y1, z0)}, color, mask);
                    else
                        pushQuad(out, m, {vec3(xa, y0, z1), vec3(xa, y0, z0), vec3(xb, y0, z0), vec3(xb, y0, z1)}, color, mask);
                    a = b;
                }
            }
            c = e;
        }
    }
}

// The extrusion in item space for a 1 m item, built once per pattern and
// colour, then only transformed each frame.
void appendSprite(std::vector<render::WorldQuad>& out, const SpritePattern& pat, u32 material, const mat4& m,
                  f32 size, u32 mask) {
    thread_local std::unordered_map<u64, std::vector<render::WorldQuad>> cache;
    const u64 key = (static_cast<u64>(reinterpret_cast<uintptr_t>(&pat)) << 24) ^ material;
    auto it = cache.find(key);
    if (it == cache.end()) {
        std::vector<render::WorldQuad> local;
        buildSprite(local, pat, material, mat4(1.0f), 1.0f, ~0u);
        it = cache.emplace(key, std::move(local)).first;
    }
    const mat4 ms = m * glm::scale(mat4(1.0f), vec3(size));
    for (render::WorldQuad q : it->second) {
        for (vec3& p : q.pos)
            p = xf(ms, p);
        q.viewMask = mask;
        out.push_back(q);
    }
}

// Unit cube faces (as in item_quads.cpp), counter-clockwise from outside.
struct CubeFace {
    world::Face face;
    std::array<vec3, 4> c;
};
constexpr std::array<CubeFace, 6> kCube = {{
    {world::Face::PosX, {vec3(0.5f, 0.5f, 0.5f), vec3(0.5f, -0.5f, 0.5f), vec3(0.5f, -0.5f, -0.5f), vec3(0.5f, 0.5f, -0.5f)}},
    {world::Face::NegX, {vec3(-0.5f, 0.5f, -0.5f), vec3(-0.5f, -0.5f, -0.5f), vec3(-0.5f, -0.5f, 0.5f), vec3(-0.5f, 0.5f, 0.5f)}},
    {world::Face::PosY, {vec3(-0.5f, 0.5f, -0.5f), vec3(-0.5f, 0.5f, 0.5f), vec3(0.5f, 0.5f, 0.5f), vec3(0.5f, 0.5f, -0.5f)}},
    {world::Face::NegY, {vec3(-0.5f, -0.5f, 0.5f), vec3(-0.5f, -0.5f, -0.5f), vec3(0.5f, -0.5f, -0.5f), vec3(0.5f, -0.5f, 0.5f)}},
    {world::Face::PosZ, {vec3(-0.5f, 0.5f, 0.5f), vec3(-0.5f, -0.5f, 0.5f), vec3(0.5f, -0.5f, 0.5f), vec3(0.5f, 0.5f, 0.5f)}},
    {world::Face::NegZ, {vec3(0.5f, 0.5f, -0.5f), vec3(0.5f, -0.5f, -0.5f), vec3(-0.5f, -0.5f, -0.5f), vec3(-0.5f, 0.5f, -0.5f)}},
}};

void appendCube(std::vector<render::WorldQuad>& out, const world::BlockRegistry& registry, world::BlockId block,
                const mat4& m, f32 edge, u32 mask) {
    // Sits on the hand: the cube's bottom centre at the grip.
    const mat4 cm = m * glm::translate(mat4(1.0f), vec3(0.0f, 0.5f * edge, 0.0f)) * glm::scale(mat4(1.0f), vec3(edge));
    for (const CubeFace& f : kCube) {
        render::WorldQuad q;
        for (u32 i = 0; i < 4; ++i)
            q.pos[i] = xf(cm, f.c[i]);
        q.uv = {vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0)};
        q.texture = render::UiTexture::Block;
        q.layer = registry.texture(block, f.face);
        q.viewMask = mask;
        out.push_back(q);
    }
}

// A painted icon: a double-sided card. Icons are drawn diagonally (handle
// bottom left, head top right), so the card is turned upright and gripped
// near its bottom-left corner.
void appendCard(std::vector<render::WorldQuad>& out, u32 layer, const mat4& m, f32 size, u32 mask) {
    const mat4 cm = m * glm::rotate(mat4(1.0f), -0.25f * std::numbers::pi_v<f32>, vec3(0.0f, 0.0f, 1.0f));
    const f32 lo = -size * 3.0f / 16.0f, hi = size * 13.0f / 16.0f;
    for (u32 side = 0; side < 2; ++side) {
        render::WorldQuad q;
        if (side == 0) {
            q.pos = {xf(cm, vec3(lo, hi, 0)), xf(cm, vec3(lo, lo, 0)), xf(cm, vec3(hi, lo, 0)), xf(cm, vec3(hi, hi, 0))};
            q.uv = {vec2(0, 0), vec2(0, 1), vec2(1, 1), vec2(1, 0)};
        } else {
            q.pos = {xf(cm, vec3(hi, hi, 0)), xf(cm, vec3(hi, lo, 0)), xf(cm, vec3(lo, lo, 0)), xf(cm, vec3(lo, hi, 0))};
            q.uv = {vec2(1, 0), vec2(1, 1), vec2(0, 1), vec2(0, 0)};
        }
        q.texture = render::UiTexture::Block;
        q.layer = layer;
        q.viewMask = mask;
        out.push_back(q);
    }
}

mat4 rotX(f32 a) { return glm::rotate(mat4(1.0f), a, vec3(1.0f, 0.0f, 0.0f)); }
mat4 rotY(f32 a) { return glm::rotate(mat4(1.0f), a, vec3(0.0f, 1.0f, 0.0f)); }
mat4 rotZ(f32 a) { return glm::rotate(mat4(1.0f), a, vec3(0.0f, 0.0f, 1.0f)); }

} // namespace

u32 heldSpritePixel(char c, u32 material) { return pixelColor(c, material); }

HeldSprite heldItemSprite(const items::ItemDesc& d) {
    HeldSprite s;
    s.material = materialColor(d.name);
    switch (d.tool.type) {
    case items::ToolType::Pickaxe: s.pattern = &kPickaxe; return s;
    case items::ToolType::Shovel: s.pattern = &kShovel; return s;
    case items::ToolType::Axe: s.pattern = &kAxe; return s;
    case items::ToolType::Hoe: s.pattern = &kHoe; return s;
    case items::ToolType::Shears: s.pattern = &kShears; s.material = rgb(217, 217, 222); return s;
    case items::ToolType::None: break;
    }
    switch (d.weapon.type) {
    case items::WeaponClass::Sword: s.pattern = &kSword; return s;
    case items::WeaponClass::Axe: s.pattern = &kWarAxe; return s;
    case items::WeaponClass::Club:
        s.pattern = has(d.name, "mace") ? &kMace : &kClub;
        if (has(d.name, "wooden"))
            s.material = rgb(150, 104, 58);
        return s;
    case items::WeaponClass::Bow: s.pattern = &kBow; return s;
    case items::WeaponClass::None: break;
    }
    switch (d.armor.slot) {
    case items::ArmorSlot::Head: s.pattern = &kHelmet; return s;
    case items::ArmorSlot::Chest: s.pattern = &kChestplate; return s;
    case items::ArmorSlot::Legs: s.pattern = &kLeggings; return s;
    case items::ArmorSlot::Feet: s.pattern = &kBoots; return s;
    case items::ArmorSlot::None: break;
    }
    const std::string_view n = d.name;
    if (d.hasTag("hide")) {
        s.pattern = &kHide;
        return s;
    }
    if (n == "feather") {
        s.pattern = &kFeather;
        s.material = rgb(226, 228, 232);
        return s;
    }
    if (n == "arrow") {
        s.pattern = &kArrowSprite;
        return s;
    }
    if (has(n, "sword") || has(n, "dagger"))
        s.pattern = &kSword;
    else if (n == "stick")
        s.pattern = &kStick;
    else if (d.kind == items::ItemKind::Material || d.kind == items::ItemKind::Consumable)
        s.pattern = &kLump;
    return s;
}

void appendHeldItem(std::vector<render::WorldQuad>& out, const items::Content* content,
                    const world::BlockRegistry& registry, HeldThing thing, const mat4& itemToWorld, f32 size,
                    u32 viewMask) {
    DC_PROFILE_ZONE();
    world::BlockId block = thing.block;
    if (thing.item != items::kNoItem) {
        if (!content || !content->items.valid(thing.item))
            return;
        const items::ItemDesc& d = content->items.info(thing.item);
        block = d.block;
        // Seeds and other items that plant a block show their own icon.
        if (block != world::kInvalidBlock) {
            if (const i32 layer = itemTextureLayer(registry, *content, thing.item); layer >= 0) {
                appendCard(out, static_cast<u32>(layer), itemToWorld, size, viewMask);
                return;
            }
        }
        if (block == world::kInvalidBlock) {
            // Tools and weapons have a solid 3D shape; other items show their
            // painted icon as a card when there is one.
            const HeldSprite s = heldItemSprite(d);
            const bool shaped = s.pattern && s.pattern != &kLump && s.pattern != &kStick;
            if (const i32 layer = itemTextureLayer(registry, *content, thing.item); layer >= 0 && !shaped) {
                appendCard(out, static_cast<u32>(layer), itemToWorld, size, viewMask);
                return;
            }
            appendSprite(out, s.pattern ? *s.pattern : kLump, s.material, itemToWorld, size, viewMask);
            return;
        }
    }
    if (block != world::kInvalidBlock && block < registry.size() && block != world::kAir)
        appendCube(out, registry, block, itemToWorld, size * 0.5f, viewMask);
}

f32 swingCurve(f32 progress) {
    if (progress < 0.0f || progress >= 1.0f)
        return 0.0f;
    // Fast chop down, slower return.
    return progress < 0.35f ? std::sin(0.5f * std::numbers::pi_v<f32> * progress / 0.35f)
                            : 0.5f + 0.5f * std::cos(std::numbers::pi_v<f32> * (progress - 0.35f) / 0.65f);
}

mat4 firstPersonHeldTransform(vec3 eye, f32 yaw, f32 pitch, f32 swing, f32 walkPhase, f32 walkAmount, bool isBlock) {
    const f32 cp = std::cos(pitch);
    const vec3 fwd(-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp);
    const vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));
    const vec3 up = glm::cross(right, fwd);
    mat4 cam(1.0f); // camera space (x right, y up, z back) -> world
    cam[0] = vec4(right, 0.0f);
    cam[1] = vec4(up, 0.0f);
    cam[2] = vec4(-fwd, 0.0f);
    cam[3] = vec4(eye, 1.0f);
    const f32 a = swingCurve(swing);
    const f32 bobX = 0.012f * walkAmount * std::sin(walkPhase * 0.5f);
    const f32 bobY = 0.010f * walkAmount * std::abs(std::cos(walkPhase * 0.5f));
    // Hand at the bottom right; during a swing it dips forward and in.
    const vec3 hand(0.34f + bobX - 0.08f * a, -0.32f + bobY - 0.06f * a, -0.48f - 0.08f * a);
    if (isBlock)
        return cam * glm::translate(mat4(1.0f), hand + vec3(0.0f, -0.04f, 0.0f)) * rotX(-0.9f * a) * rotY(0.75f);
    // Head up and away, leaning left; the swing chops it forward and down.
    return cam * glm::translate(mat4(1.0f), hand) * rotX(-1.25f * a) * rotZ(0.35f + 0.25f * a) * rotY(-1.15f) *
           rotX(-0.25f);
}

mat4 firstPersonBowTransform(vec3 eye, f32 yaw, f32 pitch, f32 draw) {
    const f32 cp = std::cos(pitch);
    const vec3 fwd(-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp);
    const vec3 right(std::cos(yaw), 0.0f, -std::sin(yaw));
    const vec3 up = glm::cross(right, fwd);
    mat4 cam(1.0f);
    cam[0] = vec4(right, 0.0f);
    cam[1] = vec4(up, 0.0f);
    cam[2] = vec4(-fwd, 0.0f);
    cam[3] = vec4(eye, 1.0f);
    const f32 d = std::clamp(draw, 0.0f, 1.0f);
    // Left of centre, a touch low; the string side faces the eye.
    const vec3 at(-0.06f, -0.30f + 0.04f * d, -0.42f + 0.08f * d);
    return cam * glm::translate(mat4(1.0f), at) * rotY(0.95f) * rotZ(-0.12f);
}

mat4 thirdPersonHeldTransform(vec3 feet, f32 yaw, f32 height, f32 swing, bool isBlock) {
    const f32 k = height / 1.8f;
    const f32 a = swingCurve(swing);
    // The avatar faces -Z with its right hand at +X, half way up.
    const mat4 body = glm::translate(mat4(1.0f), feet) * rotY(yaw);
    const vec3 hand = vec3(0.54f, 0.52f, -0.10f) * k;
    if (isBlock)
        return body * glm::translate(mat4(1.0f), hand + vec3(0.0f, 0.0f, -0.08f * k)) * rotX(-0.9f * a);
    // Sprite +X roughly forward, its face turned out and back so the third-
    // person camera behind the player sees it; head tipped forward. The swing
    // chops it forward and down.
    return body * glm::translate(mat4(1.0f), hand) * rotX(-0.45f - 1.35f * a) *
           rotY(0.5f * std::numbers::pi_v<f32> - 0.75f);
}

void SwingTracker::observe(u32 owner, u8 anim) {
    State& s = m_state[owner];
    const u8 counter = anim & 0x7Fu;
    if (!s.seen) {
        s.seen = true;
        s.lastCounter = counter;
        return;
    }
    if (counter == s.lastCounter)
        return;
    s.lastCounter = counter;
    if (s.t < 0.0f || s.t > 0.6f * kSwingSeconds)
        s.t = 0.0f;
}

void SwingTracker::start(u32 owner, bool restart) {
    State& s = m_state[owner];
    if (restart || s.t < 0.0f)
        s.t = 0.0f;
}

void SwingTracker::update(f32 dt) {
    for (auto& [owner, s] : m_state) {
        if (s.t < 0.0f)
            continue;
        s.t += std::max(dt, 0.0f);
        if (s.t >= kSwingSeconds)
            s.t = -1.0f;
    }
}

f32 SwingTracker::progress(u32 owner) const {
    auto it = m_state.find(owner);
    return it == m_state.end() || it->second.t < 0.0f ? -1.0f : it->second.t / kSwingSeconds;
}

} // namespace dc::client
