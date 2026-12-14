#pragma once
// Route planning for a player-sized body (0.6 x 1.8 m) on the voxel grid.
//
// A cell is the voxel a player's feet are in. It is standable when the feet
// and head voxels are free (air, plants, water) and there is something to
// stand on: a solid block below, a ladder, or water (swimming, or floating
// in the air just above the water). Moves, cheapest first:
//   Walk    8 neighbours on the same level (diagonals only past clear corners)
//   Jump    onto a neighbour one block up (needs headroom for the jump)
//   Drop    off an edge, up to maxDrop blocks (any height into deep water)
//   Swim    up or down through water
//   Dig     break the blocks in the way (same level, one up, or straight down)
//   Pillar  jump and place a block underneath (out of a hole or up a wall)
// Lava is never entered and never dug next to. Voxels in chunks that are not
// loaded count as solid rock that cannot be dug, so a route never leads into
// the unknown; a partial route ends at the explored cell nearest the goal.

#include <array>
#include <memory>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/world.hpp"

namespace dc::agent {

enum class MoveKind : u8 { Walk, Jump, Drop, Swim, Dig, Pillar };
std::string_view moveName(MoveKind kind);

// What one voxel is to a player.
enum class Terrain : u8 {
    Open,     // air, plants, flowers: walk through
    Water,    // swim through
    Lava,     // never
    Solid,    // stand on it, dig it
    Bedrock,  // stand on it, cannot dig (unbreakable, or an unloaded chunk)
    Tall,     // fence or wall: blocks movement, too tall to step onto
    Ladder,   // climbable: walk through and climb
};

class TerrainView {
public:
    TerrainView(const world::World& world, const world::BlockRegistry& registry)
        : m_world(world), m_registry(registry) {}

    Terrain at(ivec3 v) const;
    world::BlockId block(ivec3 v) const;
    const world::BlockRegistry& registry() const { return m_registry; }

    bool passable(ivec3 v) const;   // a body can be here (open, water, ladder)
    bool supports(ivec3 v) const;   // something to stand on top of
    bool diggable(ivec3 v) const;   // breakable, and no lava next to it
    // Feet at v: body fits and something holds it up.
    bool standable(ivec3 v) const;

private:
    const world::World& m_world;
    const world::BlockRegistry& m_registry;
};

struct NavStep {
    ivec3 cell{0};                // feet cell after the move
    MoveKind kind = MoveKind::Walk;
    std::array<ivec3, 3> digs{};  // blocks to break first (Dig), in order
    u8 digCount = 0;
};

struct NavOptions {
    bool allowDig = true;
    bool allowPillar = true;
    i32 maxDrop = 3;          // blocks; drops into water of 2+ depth may be any height
    u32 maxNodes = 20000;     // expansions before returning the best partial route
    i32 maxRange = 96;        // cells from the start (Chebyshev) the search may visit
    // Arrive when the feet cell is within this many metres (straight line) of
    // the goal cell; 0 = the goal cell itself (or, if it is not standable, the
    // nearest cell the search finds).
    f32 goalRadius = 0.0f;
    // When set, a cell only counts as arrived if from its eye the goal block
    // is within goalRadius (for digging and placing at a target block).
    bool goalFromEye = false;
};

struct NavResult {
    std::vector<NavStep> steps;  // start excluded, last step = goal (or nearest)
    bool complete = false;       // reached the goal
    u32 nodesExpanded = 0;
    f32 cost = 0.0f;
};

class Navigator {
public:
    Navigator();
    ~Navigator();
    Navigator(Navigator&&) noexcept;
    Navigator& operator=(Navigator&&) noexcept;

    NavResult find(const TerrainView& terrain, ivec3 start, ivec3 goal, const NavOptions& options);

private:
    struct Scratch;
    std::unique_ptr<Scratch> m_scratch;
};

// The cell a player standing at `feet` occupies (feet a hair above a floor
// still count as on it).
ivec3 feetCell(vec3 feet);

// The standable cell a player at `feet` is really on: feetCell when that is
// standable, else the overlapped neighbour column that holds them up (on the
// edge of a block over a drop or a puddle), else the cell below when bobbing
// over water. Falls back to feetCell.
ivec3 standingCell(const TerrainView& terrain, vec3 feet);

} // namespace dc::agent
