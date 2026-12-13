// A* on the voxel grid (see pathfinding.hpp). Scratch memory (node pool, open
// heap, open-addressing node table) lives in the Pathfinder and is reused, so
// a search allocates nothing once warm.

#include "dc/creatures/pathfinding.hpp"

#include <algorithm>
#include <cmath>

#include "dc/core/hash.hpp"
#include "dc/core/profile.hpp"

namespace dc::creatures {
namespace {

constexpr u32 kEmpty = 0xFFFFFFFFu;
constexpr f32 kDiagonal = 1.41421356f;

bool passable(Medium m, bool canSwim) { return m == Medium::Air || (canSwim && m == Medium::Water); }

f32 heuristic(ivec3 a, ivec3 b) {
    const i32 dx = std::abs(a.x - b.x), dz = std::abs(a.z - b.z), dy = std::abs(a.y - b.y);
    const i32 lo = std::min(dx, dz), hi = std::max(dx, dz);
    return static_cast<f32>(hi - lo) + kDiagonal * static_cast<f32>(lo) + static_cast<f32>(dy);
}

} // namespace

bool isStandable(const world::World& world, const MediumTable& media, ivec3 cell, const WalkerShape& shape) {
    const Medium feet = media.at(world, cell);
    if (!passable(feet, shape.canSwim))
        return false;
    for (i32 h = 1; h < shape.heightCells; ++h)
        if (!passable(media.at(world, cell + ivec3(0, h, 0)), shape.canSwim))
            return false;
    if (feet == Medium::Water)
        return true; // floating
    const Medium below = media.at(world, cell - ivec3(0, 1, 0));
    return below == Medium::Solid || (shape.canSwim && below == Medium::Water);
}

struct Pathfinder::Scratch {
    struct Node {
        ivec3 cell;
        f32 g;
        u32 parent;
        bool closed;
    };
    struct OpenEntry {
        f32 f;
        u32 node;
        bool operator<(const OpenEntry& o) const { return f > o.f; } // min-heap via std::push_heap
    };
    std::vector<Node> nodes;
    std::vector<OpenEntry> open;
    std::vector<u32> table; // open addressing: node index or kEmpty
    u32 mask = 0;

    void reset(u32 maxNodes) {
        nodes.clear();
        open.clear();
        u32 cap = 64;
        while (cap < maxNodes * 16)
            cap <<= 1;
        if (table.size() != cap)
            table.assign(cap, kEmpty);
        else
            std::fill(table.begin(), table.end(), kEmpty);
        mask = cap - 1;
    }
    // Returns the node index for cell, inserting a fresh node if absent (inserted = true).
    u32 lookup(ivec3 cell, bool& inserted) {
        u32 slot = static_cast<u32>(hashIvec3(cell.x, cell.y, cell.z)) & mask;
        for (;;) {
            const u32 idx = table[slot];
            if (idx == kEmpty) {
                table[slot] = static_cast<u32>(nodes.size());
                nodes.push_back({cell, 0.0f, kEmpty, false});
                inserted = true;
                return table[slot];
            }
            if (nodes[idx].cell == cell) {
                inserted = false;
                return idx;
            }
            slot = (slot + 1) & mask;
        }
    }
};

Pathfinder::Pathfinder() : m_scratch(std::make_unique<Scratch>()) {}
Pathfinder::~Pathfinder() = default;
Pathfinder::Pathfinder(Pathfinder&&) noexcept = default;
Pathfinder& Pathfinder::operator=(Pathfinder&&) noexcept = default;

PathResult Pathfinder::find(const world::World& world, const MediumTable& media, const PathRequest& req) {
    DC_PROFILE_ZONE();
    PathResult result;
    Scratch& s = *m_scratch;
    const u32 maxNodes = std::max<u32>(req.maxNodes, 1);
    s.reset(maxNodes);
    const WalkerShape& shape = req.shape;

    bool inserted = false;
    const u32 startIdx = s.lookup(req.start, inserted);
    s.open.push_back({heuristic(req.start, req.goal), startIdx});
    u32 best = startIdx;
    f32 bestH = heuristic(req.start, req.goal);

    const auto inRange = [&](ivec3 c) {
        const ivec3 d = glm::abs(c - req.start);
        return std::max(d.x, std::max(d.y, d.z)) <= req.maxRange;
    };
    const auto body = [&](ivec3 c) {
        for (i32 h = 0; h < shape.heightCells; ++h)
            if (!passable(media.at(world, c + ivec3(0, h, 0)), shape.canSwim))
                return false;
        return true;
    };
    const auto relax = [&](u32 from, ivec3 to, f32 cost) {
        if (!inRange(to) || s.nodes.size() * 2 > s.mask)
            return; // out of range, or the table is full (cannot happen within the expansion budget)
        const f32 g = s.nodes[from].g + cost;
        bool fresh = false;
        const u32 n = s.lookup(to, fresh);
        Scratch::Node& node = s.nodes[n];
        if (!fresh && (node.closed || node.g <= g))
            return;
        node.g = g;
        node.parent = from;
        s.open.push_back({g + heuristic(to, req.goal) * 1.05f, n});
        std::push_heap(s.open.begin(), s.open.end());
    };

    static constexpr ivec2 kDirs[8] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    u32 found = kEmpty;
    while (!s.open.empty() && result.nodesExpanded < maxNodes) {
        std::pop_heap(s.open.begin(), s.open.end());
        const Scratch::OpenEntry top = s.open.back();
        s.open.pop_back();
        if (s.nodes[top.node].closed)
            continue;
        s.nodes[top.node].closed = true;
        ++result.nodesExpanded;
        const ivec3 c = s.nodes[top.node].cell;
        const f32 h = heuristic(c, req.goal);
        if (h < bestH) {
            bestH = h;
            best = top.node;
        }
        if (c == req.goal) {
            found = top.node;
            break;
        }
        const bool inWater = media.at(world, c) == Medium::Water;
        const f32 medCost = inWater ? 2.0f : 1.0f;
        for (u32 d = 0; d < 8; ++d) {
            const ivec3 step(kDirs[d].x, 0, kDirs[d].y);
            const bool diagonal = d >= 4;
            if (diagonal && (!body(c + ivec3(step.x, 0, 0)) || !body(c + ivec3(0, 0, step.z))))
                continue;
            const f32 base = (diagonal ? kDiagonal : 1.0f) * medCost;
            const ivec3 n = c + step;
            if (isStandable(world, media, n, shape)) {
                relax(top.node, n, base);
                continue;
            }
            // Step up one block: room above our head, standable one higher.
            const ivec3 up = n + ivec3(0, 1, 0);
            if (!diagonal && passable(media.at(world, c + ivec3(0, shape.heightCells, 0)), shape.canSwim) &&
                isStandable(world, media, up, shape)) {
                relax(top.node, up, base + 0.5f);
                continue;
            }
            // Drop: the body fits at n, fall until standable.
            if (!body(n))
                continue;
            for (i32 k = 1; k <= shape.maxDrop; ++k) {
                const ivec3 down = n - ivec3(0, k, 0);
                if (!passable(media.at(world, down), shape.canSwim))
                    break;
                if (isStandable(world, media, down, shape)) {
                    relax(top.node, down, base + 0.3f * static_cast<f32>(k));
                    break;
                }
            }
        }
        if (inWater) { // swim up and down
            for (i32 dy : {1, -1}) {
                const ivec3 n = c + ivec3(0, dy, 0);
                if (isStandable(world, media, n, shape))
                    relax(top.node, n, medCost);
            }
        }
    }

    const u32 end = found != kEmpty ? found : best;
    result.complete = found != kEmpty;
    for (u32 n = end; n != kEmpty && n != startIdx; n = s.nodes[n].parent)
        result.cells.push_back(s.nodes[n].cell);
    std::reverse(result.cells.begin(), result.cells.end());
    return result;
}

} // namespace dc::creatures
