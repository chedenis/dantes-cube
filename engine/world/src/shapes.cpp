// Block shapes: boxes on a 1/8 m grid, orientation variants and placement.

#include "dc/world/shapes.hpp"

#include <cmath>
#include <numbers>

namespace dc::world {
namespace {

// A box in eighths of a voxel.
struct Box8 {
    i32 x0, y0, z0, x1, y1, z1;
};

// Rotates a box defined for facing North (-Z) about the voxel's vertical axis.
Box8 rotate(Box8 b, Facing f) {
    auto map = [f](i32 x, i32 z, i32& ox, i32& oz) {
        switch (f) {
        case Facing::North: ox = x; oz = z; break;
        case Facing::East: ox = 8 - z; oz = x; break;
        case Facing::South: ox = 8 - x; oz = 8 - z; break;
        case Facing::West: ox = z; oz = 8 - x; break;
        }
    };
    i32 ax = 0, az = 0, bx = 0, bz = 0;
    map(b.x0, b.z0, ax, az);
    map(b.x1, b.z1, bx, bz);
    return {std::min(ax, bx), b.y0, std::min(az, bz), std::max(ax, bx), b.y1, std::max(az, bz)};
}

Box8 flipY(Box8 b) {
    return {b.x0, 8 - b.y1, b.z0, b.x1, 8 - b.y0, b.z1};
}

void push(ShapeBoxes& out, Box8 b) {
    if (out.count >= kMaxShapeBoxes)
        return;
    constexpr f32 k = 1.0f / 8.0f;
    out.boxes[out.count++] = {vec3(static_cast<f32>(b.x0), static_cast<f32>(b.y0), static_cast<f32>(b.z0)) * k,
                              vec3(static_cast<f32>(b.x1), static_cast<f32>(b.y1), static_cast<f32>(b.z1)) * k};
}

const char* facingSuffix(Facing f) {
    switch (f) {
    case Facing::North: return "";
    case Facing::East: return "_east";
    case Facing::South: return "_south";
    case Facing::West: return "_west";
    }
    return "";
}

Facing opposite(Facing f) {
    return static_cast<Facing>((static_cast<u32>(f) + 2) % kFacingCount);
}

} // namespace

ShapeBoxes shapeBoxes(const BlockInfo& info, u8 links, bool collision) {
    ShapeBoxes out;
    switch (info.shape) {
    case BlockShape::Cube:
        push(out, {0, 0, 0, 8, 8, 8});
        break;
    case BlockShape::Slab:
        push(out, info.top ? Box8{0, 4, 0, 8, 8, 8} : Box8{0, 0, 0, 8, 4, 8});
        break;
    case BlockShape::Stairs: {
        Box8 base{0, 0, 0, 8, 4, 8};
        Box8 step = rotate({0, 4, 0, 8, 8, 4}, info.facing);
        if (info.top) {
            base = flipY(base);
            step = flipY(step);
        }
        push(out, base);
        push(out, step);
        break;
    }
    case BlockShape::Ladder:
        push(out, rotate({0, 0, 7, 8, 8, 8}, info.facing));
        break;
    case BlockShape::Fence: {
        push(out, {3, 0, 3, 5, 8, 5});
        struct Side {
            u8 bit;
            i32 x0, z0, x1, z1;
        };
        static constexpr Side kSides[4] = {{kLinkPosX, 5, 3, 8, 5},
                                           {kLinkNegX, 0, 3, 3, 5},
                                           {kLinkPosZ, 3, 5, 5, 8},
                                           {kLinkNegZ, 3, 0, 5, 3}};
        for (const Side& s : kSides) {
            if (!(links & s.bit))
                continue;
            if (collision) {
                push(out, {s.x0, 0, s.z0, s.x1, 8, s.z1});
            } else {
                push(out, {s.x0, 2, s.z0, s.x1, 3, s.z1});
                push(out, {s.x0, 5, s.z0, s.x1, 6, s.z1});
            }
        }
        break;
    }
    case BlockShape::Cross:
        break;
    case BlockShape::Sign: // board on a post, text on the -Z side for North (keep in step with signFace)
        push(out, rotate({3, 0, 3, 5, 4, 5}, info.facing));
        push(out, rotate({0, 4, 3, 8, 8, 4}, info.facing));
        break;
    case BlockShape::WallSign: // board against the wall behind (+Z for North), like a ladder
        push(out, rotate({0, 2, 7, 8, 6, 8}, info.facing));
        break;
    case BlockShape::Carpet:
        push(out, {0, 0, 0, 8, 1, 8});
        break;
    // Circuit shapes (dc/world/circuits.hpp): their boxes land with the circuits implementation.
    case BlockShape::Wire:
    case BlockShape::Lever:
    case BlockShape::Button:
    case BlockShape::Plate:
    case BlockShape::LogicAnd:
    case BlockShape::LogicOr:
    case BlockShape::LogicNot:
    case BlockShape::PistonBase:
    case BlockShape::PistonHead:
    case BlockShape::Hopper:
        break; // TODO(circuits)
    }
    return out;
}

bool fenceLinksTo(const BlockRegistry& registry, BlockId neighbor) {
    if (neighbor >= registry.size())
        return false;
    const BlockInfo& n = registry.info(neighbor);
    return n.shape == BlockShape::Fence || (n.shape == BlockShape::Cube && n.solid && n.opaque);
}

BlockId addShapedFamily(BlockRegistry& registry, const BlockDesc& base) {
    BlockDesc d = base;
    d.family.clear();
    d.facing = Facing::North;
    d.top = false;
    if (d.shape == BlockShape::Ladder || d.shape == BlockShape::Cross)
        d.cutout = true;
    if (d.shape == BlockShape::Ladder)
        d.climbable = true;
    const bool sign = d.shape == BlockShape::Sign;
    if (sign || d.shape == BlockShape::WallSign) {
        d.shape = BlockShape::Sign;
        d.solid = false;
        d.opaque = false;
    }
    const BlockId family = registry.add(d);
    if (family == kInvalidBlock)
        return kInvalidBlock;

    const bool facings = d.shape == BlockShape::Stairs || d.shape == BlockShape::Ladder || sign;
    const bool halves = d.shape == BlockShape::Stairs || d.shape == BlockShape::Slab || sign;
    // Order matters: shapedVariant() computes ids as family + facing + 4 * top.
    for (u32 top = 0; top < (halves ? 2u : 1u); ++top)
        for (u32 f = 0; f < (facings ? kFacingCount : 1u); ++f) {
            if (top == 0 && f == 0)
                continue;
            BlockDesc v = d;
            v.facing = static_cast<Facing>(f);
            if (sign) { // the second "half" of a sign family is the wall-mounted board
                v.shape = top != 0 ? BlockShape::WallSign : BlockShape::Sign;
                v.name = base.name + facingSuffix(v.facing) + (top != 0 ? "_wall" : "");
                v.family = base.name;
                registry.add(v);
                continue;
            }
            v.top = top != 0;
            v.name = base.name + facingSuffix(v.facing) + (v.top ? "_top" : "");
            v.family = base.name;
            registry.add(v);
        }
    return family;
}

BlockId shapedVariant(const BlockRegistry& registry, BlockId family, Facing facing, bool top) {
    if (family >= registry.size())
        return kInvalidBlock;
    const BlockInfo& fi = registry.info(family);
    u32 offset = 0;
    if (fi.shape == BlockShape::Sign && fi.family == family) {
        const u32 id = family + static_cast<u32>(facing) + (top ? kFacingCount : 0u);
        if (id >= registry.size())
            return kInvalidBlock;
        const BlockInfo& v = registry.info(static_cast<BlockId>(id));
        const BlockShape want = top ? BlockShape::WallSign : BlockShape::Sign;
        return v.family == family && v.facing == facing && v.shape == want ? static_cast<BlockId>(id) : kInvalidBlock;
    }
    switch (fi.shape) {
    case BlockShape::Stairs: offset = static_cast<u32>(facing) + (top ? kFacingCount : 0u); break;
    case BlockShape::Slab: offset = top ? 1u : 0u; break;
    case BlockShape::Ladder: offset = static_cast<u32>(facing); break;
    default: return family;
    }
    const u32 id = family + offset;
    if (id >= registry.size())
        return kInvalidBlock;
    const BlockInfo& v = registry.info(static_cast<BlockId>(id));
    if (v.family != family || v.top != (fi.shape == BlockShape::Ladder ? false : top) ||
        (fi.shape != BlockShape::Slab && v.facing != facing))
        return kInvalidBlock;
    return static_cast<BlockId>(id);
}

Facing facingFromYaw(f32 yaw) {
    // Yaw 0 looks down -Z (North); positive yaw turns toward -X (West).
    constexpr f32 kQuarter = std::numbers::pi_v<f32> * 0.5f;
    const i32 q = static_cast<i32>(std::lround(yaw / kQuarter));
    static constexpr Facing kByQuarter[4] = {Facing::North, Facing::West, Facing::South, Facing::East};
    return kByQuarter[static_cast<u32>(((q % 4) + 4) % 4)];
}

BlockId placementVariant(const BlockRegistry& registry, BlockId block, f32 yaw, ivec3 hitNormal) {
    if (block >= registry.size())
        return block;
    const BlockInfo& info = registry.info(block);
    const BlockId family = info.family;
    const bool underside = hitNormal.y < 0;
    switch (info.shape) {
    case BlockShape::Stairs: return shapedVariant(registry, family, facingFromYaw(yaw), underside);
    case BlockShape::Slab: return shapedVariant(registry, family, Facing::North, underside);
    case BlockShape::Ladder: {
        Facing f = opposite(facingFromYaw(yaw)); // face the player
        if (hitNormal.y == 0) {
            if (hitNormal.x > 0) f = Facing::East;
            else if (hitNormal.x < 0) f = Facing::West;
            else if (hitNormal.z > 0) f = Facing::South;
            else if (hitNormal.z < 0) f = Facing::North;
        }
        return shapedVariant(registry, family, f);
    }
    case BlockShape::Sign:
    case BlockShape::WallSign: {
        // Out of a clicked side face it hangs on that wall; on top (or under)
        // a block it stands, turned to face the player.
        if (hitNormal.y == 0 && hitNormal != ivec3(0)) {
            Facing f = Facing::North;
            if (hitNormal.x > 0) f = Facing::East;
            else if (hitNormal.x < 0) f = Facing::West;
            else if (hitNormal.z > 0) f = Facing::South;
            return shapedVariant(registry, family, f, true);
        }
        return shapedVariant(registry, family, opposite(facingFromYaw(yaw)), false);
    }
    default: return block;
    }
}

} // namespace dc::world
