#pragma once
// Private to the towns code: voxel structure templates made of abstract roles
// (wall, roof, light, ...). A TownPalette turns roles into block ids per style,
// so one template serves every town style.

#include <array>
#include <unordered_map>
#include <vector>

#include "dc/core/hash.hpp"
#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::game::towns {

// Compass directions on the XZ plane: north is -Z, east is +X.
enum class Facing : u8 { North = 0, East = 1, South = 2, West = 3 };

constexpr ivec2 facingDir(Facing f) {
    switch (f) {
    case Facing::North: return {0, -1};
    case Facing::East: return {1, 0};
    case Facing::South: return {0, 1};
    default: return {-1, 0};
    }
}
constexpr Facing rotated(Facing f, i32 quarterTurns) {
    return static_cast<Facing>((static_cast<i32>(f) + quarterTurns) & 3);
}
constexpr Facing opposite(Facing f) { return rotated(f, 2); }

// Rotates an XZ offset clockwise (seen from above) by quarter turns: north -> east.
constexpr ivec2 rotateXZ(ivec2 v, i32 quarterTurns) {
    switch (quarterTurns & 3) {
    case 0: return v;
    case 1: return {-v.y, v.x};
    case 2: return {-v.x, -v.y};
    default: return {v.y, -v.x};
    }
}

enum class Role : u8 {
    Keep = 0,  // leave the voxel as generated
    Air,       // carve out
    Ground,    // grass (terraforming and garden beds)
    Soil,      // dirt
    Foundation,
    Floor,
    Wall,
    WallAlt,   // accent panels (timber cross frames, mossy bricks)
    Beam,      // corner posts and the beam course under the roof
    Window,
    Roof,
    RoofStair, // oriented: ascends toward its facing
    RoofAlt,   // second roof material (shingles on some timber houses)
    RoofAltStair,
    Gable,     // wall between the roof slopes
    Stair,     // oriented stone steps (cellar, church)
    Ladder,    // oriented: faces away from its wall
    Bench,     // oriented wooden stairs used as a seat (high back toward its facing)
    Road,
    Plaza,
    Light,
    Post,      // lamp posts, stall posts (a fence where one exists)
    Fence,
    Barrel,
    Crate,
    Hay,
    ClothA,
    ClothB,
    Flower,
    FlowerAlt,
    Hedge,     // leaves: hedges and tree crowns
    Trunk,
    Bell,
    CryptWall,
    CryptFloor,
    Bone,
    GateFrame,
    GateCore,
    DimLight,
    Bars,
    Furnace,   // workstations (trading): one per house sets its villager's trade
    Workbench,
    Campfire,
    Bookshelf, // librarian
    BrewingStand, // alchemist
    CartographyTable, // cartographer
    Door,      // oriented by the door's closed facing: an oak door's bottom half, left open
    DoorTop,   // its top half
    Count
};
inline constexpr usize kRoleCount = static_cast<usize>(Role::Count);

constexpr bool isOriented(Role r) {
    return r == Role::RoofStair || r == Role::RoofAltStair || r == Role::Stair || r == Role::Ladder || r == Role::Bench ||
           r == Role::Door || r == Role::DoorTop;
}

struct Cell {
    Role role = Role::Keep;
    Facing facing = Facing::North;
};

// A dense box of cells. `anchor` is the cell placed at the placement position.
// Templates face south: their front door is on the +Z side.
struct Structure {
    ivec3 size{0};
    ivec3 anchor{0};
    std::vector<Cell> cells;

    const Cell& at(ivec3 p) const {
        return cells[static_cast<usize>(p.x + p.z * size.x + p.y * size.x * size.z)];
    }
};

// Sparse builder: set cells at any coordinates (relative to the anchor), then bake.
class StructureBuilder {
public:
    // Builder coordinates minus `origin` are the template coordinates; the
    // template coordinate (0,0,0) is the anchor.
    explicit StructureBuilder(ivec3 origin = ivec3(0)) : m_origin(origin) {}

    void set(i32 x, i32 y, i32 z, Role r, Facing f = Facing::North) {
        x -= m_origin.x, y -= m_origin.y, z -= m_origin.z;
        m_cells[key(x, y, z)] = {x, y, z, {r, f}};
    }
    void box(ivec3 lo, ivec3 hi, Role r, Facing f = Facing::North) {
        for (i32 y = lo.y; y <= hi.y; ++y)
            for (i32 z = lo.z; z <= hi.z; ++z)
                for (i32 x = lo.x; x <= hi.x; ++x)
                    set(x, y, z, r, f);
    }
    // Only where nothing has been set yet.
    void fillEmpty(ivec3 lo, ivec3 hi, Role r) {
        for (i32 y = lo.y; y <= hi.y; ++y)
            for (i32 z = lo.z; z <= hi.z; ++z)
                for (i32 x = lo.x; x <= hi.x; ++x)
                    if (get(x, y, z) == Role::Keep)
                        set(x, y, z, r);
    }
    Role get(i32 x, i32 y, i32 z) const {
        const auto it = m_cells.find(key(x - m_origin.x, y - m_origin.y, z - m_origin.z));
        return it == m_cells.end() ? Role::Keep : it->second.cell.role;
    }
    Structure bake() const;

private:
    struct Entry {
        i32 x, y, z;
        Cell cell;
    };
    static u64 key(i32 x, i32 y, i32 z) {
        return (static_cast<u64>(static_cast<u32>(x) & 0xFFFFF) << 40) |
               (static_cast<u64>(static_cast<u32>(y) & 0xFFFFF) << 20) | (static_cast<u64>(static_cast<u32>(z) & 0xFFFFF));
    }
    ivec3 m_origin;
    std::unordered_map<u64, Entry> m_cells;
};

// A structure placed in the world: anchor at `pos`, rotated `turns` quarter turns
// clockwise (a template's south-facing front ends up facing rotated(South, turns)).
struct Placement {
    const Structure* structure = nullptr;
    ivec3 pos{0};
    i32 turns = 0;
    ivec3 lo{0}, hi{0}; // inclusive world bounds
};
Placement place(const Structure& s, ivec3 pos, i32 turns);
// World position of a template cell (relative to the anchor) after placement.
ivec3 toWorld(const Placement& p, ivec3 templateCell);

// Block ids per role and style, resolved from the registry with fallbacks.
// kInvalidBlock means "nothing suitable exists": the cell is left as generated.
struct TownPalette {
    std::array<std::array<world::BlockId, 4>, kRoleCount> ids{}; // [role][facing]
    world::BlockId get(Cell c) const { return ids[static_cast<usize>(c.role)][static_cast<usize>(c.facing)]; }
    world::BlockId get(Role r) const { return ids[static_cast<usize>(r)][0]; }
};

// Small deterministic RNG (SplitMix64).
struct Rng {
    u64 state;
    u64 next() {
        state += 0x9E3779B97F4A7C15ull;
        return mix64(state);
    }
    i32 range(i32 lo, i32 hi) { return lo + static_cast<i32>(next() % static_cast<u64>(hi - lo + 1)); }
    bool chance(u32 percent) { return next() % 100u < percent; }
};

} // namespace dc::game::towns
