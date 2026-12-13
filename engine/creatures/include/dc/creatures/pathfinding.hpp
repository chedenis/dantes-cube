#pragma once
// A* over the voxel grid for walking creatures. A cell is a voxel a creature
// can stand in: its body (heightCells voxels) is free and there is ground
// under it, or water when the creature swims. Moves: 8 horizontal neighbours
// (diagonals only when both sides are clear), one-block step ups, drops of up
// to maxDrop blocks, and up/down in water for swimmers. Lava is never entered.
//
// Every search has a node budget; when it runs out the path leads to the
// explored cell nearest the goal (complete = false), so a creature always
// makes progress and the server's per-tick cost stays bounded.

#include <memory>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/creatures/medium.hpp"
#include "dc/world/world.hpp"

namespace dc::creatures {

struct WalkerShape {
    i32 heightCells = 1; // voxels of headroom needed
    i32 maxDrop = 3;
    bool canSwim = false;
};

struct PathRequest {
    ivec3 start{0};
    ivec3 goal{0};
    WalkerShape shape;
    u32 maxNodes = 768;   // expansions before giving up with a partial path
    i32 maxRange = 40;    // cells from start (Chebyshev) the search may visit
};

struct PathResult {
    std::vector<ivec3> cells; // cells to walk through, start excluded, goal (or nearest) last
    bool complete = false;    // reached the goal
    u32 nodesExpanded = 0;
};

// Can a creature of this shape stand in `cell`?
bool isStandable(const world::World& world, const MediumTable& media, ivec3 cell, const WalkerShape& shape);

// Reusable search state; keep one per thread to avoid allocating per query.
class Pathfinder {
public:
    Pathfinder();
    ~Pathfinder();
    Pathfinder(Pathfinder&&) noexcept;
    Pathfinder& operator=(Pathfinder&&) noexcept;

    PathResult find(const world::World& world, const MediumTable& media, const PathRequest& request);

private:
    struct Scratch;
    std::unique_ptr<Scratch> m_scratch;
};

} // namespace dc::creatures
