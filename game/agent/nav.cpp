#include "nav.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>

#include "dc/core/hash.hpp"
#include "dc/world/coords.hpp"

namespace dc::agent {

std::string_view moveName(MoveKind kind) {
    switch (kind) {
    case MoveKind::Walk: return "walk";
    case MoveKind::Jump: return "jump";
    case MoveKind::Drop: return "drop";
    case MoveKind::Swim: return "swim";
    case MoveKind::Dig: return "dig";
    case MoveKind::Pillar: return "pillar";
    }
    return "?";
}

ivec3 feetCell(vec3 feet) { return world::voxelAt(feet + vec3(0.0f, 0.05f, 0.0f)); }

ivec3 standingCell(const TerrainView& t, vec3 feet) {
    const ivec3 c = feetCell(feet);
    if (t.standable(c))
        return c;
    // On the edge of a block: the box (0.6 m wide) overlaps up to four columns.
    ivec3 best = c;
    f32 bestDist = 1e9f;
    for (const f32 dx : {-0.29f, 0.29f})
        for (const f32 dz : {-0.29f, 0.29f}) {
            const ivec3 v = feetCell(feet + vec3(dx, 0.0f, dz));
            if (v == c || !t.standable(v))
                continue;
            const f32 d = glm::length(vec2(feet.x - (static_cast<f32>(v.x) + 0.5f), feet.z - (static_cast<f32>(v.z) + 0.5f)));
            if (d < bestDist) {
                bestDist = d;
                best = v;
            }
        }
    if (best == c && t.standable(c - ivec3(0, 1, 0)))
        return c - ivec3(0, 1, 0); // bobbing just above a swimmable cell
    return best;
}

// ---- terrain -----------------------------------------------------------------

world::BlockId TerrainView::block(ivec3 v) const { return m_world.getBlock(v); }

Terrain TerrainView::at(ivec3 v) const {
    if (!m_world.hasChunk(world::chunkOf(v)))
        return Terrain::Bedrock;
    const world::BlockInfo& info = m_registry.info(m_world.getBlock(v));
    if (info.fluid == world::Fluid::Lava)
        return Terrain::Lava;
    if (info.fluid == world::Fluid::Water)
        return info.solid ? Terrain::Solid : Terrain::Water; // waterlogged plants are non-solid water
    if (info.climbable)
        return Terrain::Ladder;
    if (!info.solid)
        return Terrain::Open;
    if (info.shape == world::BlockShape::Fence)
        return Terrain::Tall;
    return info.hardness < 0.0f ? Terrain::Bedrock : Terrain::Solid;
}

bool TerrainView::passable(ivec3 v) const {
    const Terrain t = at(v);
    return t == Terrain::Open || t == Terrain::Water || t == Terrain::Ladder;
}

bool TerrainView::supports(ivec3 v) const {
    const Terrain t = at(v);
    return t == Terrain::Solid || t == Terrain::Bedrock || t == Terrain::Ladder;
}

bool TerrainView::diggable(ivec3 v) const {
    const Terrain t = at(v);
    if (t != Terrain::Solid && t != Terrain::Tall)
        return false;
    static constexpr ivec3 kAround[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
    for (const ivec3& d : kAround)
        if (at(v + d) == Terrain::Lava)
            return false;
    return true;
}

bool TerrainView::standable(ivec3 v) const {
    if (!passable(v) || !passable(v + ivec3(0, 1, 0)))
        return false;
    const Terrain feet = at(v);
    if (feet == Terrain::Water || feet == Terrain::Ladder)
        return true;
    const Terrain below = at(v - ivec3(0, 1, 0));
    if (below == Terrain::Water) {
        // Floating at the surface: the body sits in the air over water. Only
        // where the water is deep enough to swim in; in a one-block puddle
        // you stand on its floor (in the water cell) instead.
        return at(v - ivec3(0, 2, 0)) == Terrain::Water;
    }
    return below == Terrain::Solid || below == Terrain::Bedrock || below == Terrain::Ladder;
}

// ---- search ------------------------------------------------------------------

namespace {

struct CellHash {
    usize operator()(const ivec3& c) const { return static_cast<usize>(hashIvec3(c.x, c.y, c.z)); }
};

f32 heuristic(ivec3 a, ivec3 b) {
    const i32 dx = std::abs(a.x - b.x), dz = std::abs(a.z - b.z), dy = std::abs(a.y - b.y);
    const i32 lo = std::min(dx, dz), hi = std::max(dx, dz);
    return static_cast<f32>(hi - lo) + 1.41421356f * static_cast<f32>(lo) + static_cast<f32>(dy);
}

f32 distanceToGoal(ivec3 cell, ivec3 goal, bool fromEye) {
    if (!fromEye)
        return glm::length(vec3(cell - goal));
    const vec3 eye = vec3(cell) + vec3(0.5f, 1.62f, 0.5f);
    const vec3 closest = glm::clamp(eye, vec3(goal), vec3(goal) + vec3(1.0f));
    return glm::distance(eye, closest);
}

constexpr f32 kDigCost = 2.5f;     // per block broken
constexpr f32 kPillarCost = 4.0f;
constexpr f32 kWaterFactor = 1.8f; // swimming is slower than walking

} // namespace

struct Navigator::Scratch {
    struct Node {
        ivec3 cell{0};
        f32 g = 0.0f;
        u32 parent = 0xFFFFFFFFu;
        NavStep via{};
        bool closed = false;
    };
    struct Open {
        f32 f;
        u32 node;
        bool operator>(const Open& o) const { return f > o.f; }
    };
    std::vector<Node> nodes;
    std::unordered_map<ivec3, u32, CellHash> index;
    std::priority_queue<Open, std::vector<Open>, std::greater<Open>> open;
};

Navigator::Navigator() : m_scratch(std::make_unique<Scratch>()) {}
Navigator::~Navigator() = default;
Navigator::Navigator(Navigator&&) noexcept = default;
Navigator& Navigator::operator=(Navigator&&) noexcept = default;

NavResult Navigator::find(const TerrainView& t, ivec3 start, ivec3 goal, const NavOptions& opt) {
    NavResult result;
    Scratch& s = *m_scratch;
    s.nodes.clear();
    s.index.clear();
    s.open = {};

    const auto arrived = [&](ivec3 c) {
        if (opt.goalRadius <= 0.0f)
            return c == goal;
        return distanceToGoal(c, goal, opt.goalFromEye) <= opt.goalRadius && c != goal;
    };
    const auto inRange = [&](ivec3 c) {
        const ivec3 d = glm::abs(c - start);
        return std::max(d.x, std::max(d.y, d.z)) <= opt.maxRange;
    };
    const auto relax = [&](u32 from, const NavStep& step, f32 cost) {
        if (!inRange(step.cell))
            return;
        const f32 g = s.nodes[from].g + cost;
        auto [it, fresh] = s.index.try_emplace(step.cell, static_cast<u32>(s.nodes.size()));
        if (fresh)
            s.nodes.push_back({step.cell});
        Scratch::Node& n = s.nodes[it->second];
        if (!fresh && (n.closed || n.g <= g))
            return;
        n.g = g;
        n.parent = from;
        n.via = step;
        s.open.push({g + heuristic(step.cell, goal) * 1.05f, it->second});
    };

    s.index.emplace(start, 0u);
    s.nodes.push_back({start});
    s.open.push({heuristic(start, goal), 0u});
    u32 best = 0;
    f32 bestH = distanceToGoal(start, goal, opt.goalFromEye);
    u32 found = 0xFFFFFFFFu;

    static constexpr ivec2 kDirs[8] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}, {1, 1}, {1, -1}, {-1, 1}, {-1, -1}};
    const ivec3 up(0, 1, 0);
    while (!s.open.empty() && result.nodesExpanded < opt.maxNodes) {
        const Scratch::Open top = s.open.top();
        s.open.pop();
        if (s.nodes[top.node].closed)
            continue;
        s.nodes[top.node].closed = true;
        ++result.nodesExpanded;
        const ivec3 c = s.nodes[top.node].cell;
        if (arrived(c)) {
            found = top.node;
            break;
        }
        const f32 h = distanceToGoal(c, goal, opt.goalFromEye);
        if (h < bestH) {
            bestH = h;
            best = top.node;
        }

        const bool inWater = t.at(c) == Terrain::Water;
        const bool onLadder = t.at(c) == Terrain::Ladder;
        // Standing on a block this route places (a pillar) counts as ground too.
        const bool onPillar = top.node != 0 && s.nodes[top.node].via.kind == MoveKind::Pillar;
        const bool grounded = t.supports(c - up) || inWater || onLadder || t.at(c - up) == Terrain::Water || onPillar;
        const f32 medium = inWater ? kWaterFactor : 1.0f;
        // Room to jump from here: the voxel above the head is free.
        const bool headroom = t.passable(c + ivec3(0, 2, 0));

        for (u32 d = 0; d < 8; ++d) {
            const ivec3 step(kDirs[d].x, 0, kDirs[d].y);
            const bool diagonal = d >= 4;
            const ivec3 n = c + step;
            const f32 base = (diagonal ? 1.41421356f : 1.0f) * medium;
            if (diagonal) {
                // Corners must be clear for the whole body, and only plain walking cuts them.
                const ivec3 a = c + ivec3(step.x, 0, 0), b = c + ivec3(0, 0, step.z);
                if (!t.passable(a) || !t.passable(a + up) || !t.passable(b) || !t.passable(b + up))
                    continue;
                if (t.standable(n))
                    relax(top.node, {n, inWater ? MoveKind::Swim : MoveKind::Walk}, base);
                continue;
            }
            if (t.standable(n)) {
                relax(top.node, {n, inWater || t.at(n) == Terrain::Water ? MoveKind::Swim : MoveKind::Walk}, base);
                continue;
            }
            const bool bodyFits = t.passable(n) && t.passable(n + up);
            // One block up: jump (or swim up and climb out over a ledge).
            if (grounded && headroom && t.standable(n + up)) {
                relax(top.node, {n + up, MoveKind::Jump}, base + 1.0f);
                continue;
            }
            if (bodyFits) {
                // Off an edge: fall until something holds us. Water breaks any fall.
                for (i32 k = 1; k <= 64; ++k) {
                    const ivec3 down = n - ivec3(0, k, 0);
                    if (!t.passable(down))
                        break;
                    const bool water = t.at(down) == Terrain::Water || t.at(down - up) == Terrain::Water;
                    if (t.standable(down)) {
                        if (k <= opt.maxDrop || water)
                            relax(top.node, {down, MoveKind::Drop}, base + 0.4f * static_cast<f32>(k));
                        break;
                    }
                }
                continue;
            }
            if (!opt.allowDig || !grounded)
                continue;
            // Dig through: same level (feet and head blocks) ...
            if (t.supports(n - up)) {
                NavStep dig{n, MoveKind::Dig};
                bool ok = true;
                for (const ivec3 v : {n + up, n}) // head first, so nothing falls on us
                    if (!t.passable(v)) {
                        if (!t.diggable(v)) {
                            ok = false;
                            break;
                        }
                        dig.digs[dig.digCount++] = v;
                    }
                if (ok && dig.digCount > 0)
                    relax(top.node, dig, base + kDigCost * static_cast<f32>(dig.digCount));
            }
            // ... or one up: a staircase cut into the wall.
            if (t.supports(n)) {
                NavStep dig{n + up, MoveKind::Dig};
                bool ok = true;
                for (const ivec3 v : {c + ivec3(0, 2, 0), n + ivec3(0, 2, 0), n + up})
                    if (!t.passable(v)) {
                        if (!t.diggable(v)) {
                            ok = false;
                            break;
                        }
                        dig.digs[dig.digCount++] = v;
                    }
                if (ok && dig.digCount > 0)
                    relax(top.node, dig, base + 1.0f + kDigCost * static_cast<f32>(dig.digCount));
            }
        }

        // Vertical moves.
        if (inWater || onLadder) {
            if (t.standable(c + up))
                relax(top.node, {c + up, MoveKind::Swim}, medium);
            if (t.standable(c - up))
                relax(top.node, {c - up, MoveKind::Swim}, medium);
        }
        if (opt.allowPillar && !inWater && (t.supports(c - up) || onPillar) && t.passable(c + ivec3(0, 2, 0)) &&
            t.at(c) == Terrain::Open)
            relax(top.node, {c + up, MoveKind::Pillar}, kPillarCost);
        if (opt.allowDig && !inWater && t.supports(c - up) && t.diggable(c - up) && t.supports(c - ivec3(0, 2, 0))) {
            NavStep dig{c - up, MoveKind::Dig};
            dig.digs[dig.digCount++] = c - up;
            relax(top.node, dig, 1.0f + kDigCost);
        }
    }

    const u32 end = found != 0xFFFFFFFFu ? found : best;
    result.complete = found != 0xFFFFFFFFu;
    result.cost = s.nodes[end].g;
    for (u32 n = end; n != 0; n = s.nodes[n].parent)
        result.steps.push_back(s.nodes[n].via);
    std::reverse(result.steps.begin(), result.steps.end());
    return result;
}

} // namespace dc::agent
