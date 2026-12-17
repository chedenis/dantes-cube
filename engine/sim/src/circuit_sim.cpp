#include "circuit_sim.hpp"

#include <algorithm>
#include <cmath>
#include <deque>

#include "dc/core/log.hpp"
#include "dc/world/fluid.hpp"

namespace dc::sim {

using world::BlockId;
using world::CircuitKind;
using world::CircuitPart;

namespace {

constexpr ivec3 kSides6[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
constexpr ivec3 kFlat4[4] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};

bool isSource(CircuitKind k) {
    return k == CircuitKind::Lever || k == CircuitKind::Button || k == CircuitKind::PressurePlate ||
           k == CircuitKind::PowerBlock;
}

bool isUser(CircuitKind k) {
    return k == CircuitKind::Lamp || k == CircuitKind::Door || k == CircuitKind::Piston || k == CircuitKind::Hopper;
}

bool onFloor(CircuitKind k) { return world::circuitNeedsFloor(k); }

} // namespace

struct CircuitSim::Ctx {
    world::World& world;
    net::Tick now;
    const CircuitHooks& hooks;
    std::vector<net::BlockEdit>& edits;
};

CircuitSim::CircuitSim(const world::BlockRegistry& registry, CircuitParams params)
    : m_registry(registry), m_table(registry), m_params(params), m_doors(registry) {}

void CircuitSim::onBlockChanged(ivec3 v) {
    if (enabled())
        m_dirty.insert(v);
}

void CircuitSim::onChunkLoaded(const world::World& world, world::ChunkCoord c) {
    if (!enabled())
        return;
    const world::ChunkData* chunk = world.findChunk(c);
    if (!chunk || (chunk->isUniform() && !m_table.isCircuit(chunk->get(0u))))
        return;
    static thread_local std::vector<BlockId> dense(world::kChunkVolume);
    chunk->copyTo(dense);
    const ivec3 o = c.origin();
    for (u32 i = 0; i < world::kChunkVolume; ++i)
        if (m_table.isCircuit(dense[i]))
            m_dirty.insert(o + ivec3(static_cast<i32>(i % world::kChunkSize),
                                     static_cast<i32>(i / (world::kChunkSize * world::kChunkSize)),
                                     static_cast<i32>((i / world::kChunkSize) % world::kChunkSize)));
}

void CircuitSim::onChunkUnloaded(world::ChunkCoord c) {
    auto inside = [&](ivec3 v) { return world::chunkOf(v) == c; };
    std::erase_if(m_dirty, inside);
    for (auto& [due, cells] : m_logic)
        std::erase_if(cells, inside);
    std::erase_if(m_logic, [](const auto& kv) { return kv.second.empty(); });
    std::erase_if(m_logicDue, [&](const auto& kv) { return inside(kv.first); });
    std::erase_if(m_buttons, [&](const auto& kv) { return inside(kv.first); });
    std::erase_if(m_plates, [&](const auto& kv) { return inside(kv.first); });
    std::erase_if(m_doorPower, [&](const auto& kv) { return inside(kv.first); });
    std::erase_if(m_hoppers, inside);
    std::erase_if(m_plateCells, inside);
    std::erase_if(m_lockedHoppers, inside);
}

BlockId CircuitSim::used(BlockId block) const {
    CircuitPart p = m_table.part(block);
    switch (p.kind) {
    case CircuitKind::Lever: return m_table.withOn(block, !p.on);
    case CircuitKind::Button: return p.on ? world::kInvalidBlock : m_table.withOn(block, true);
    case CircuitKind::Logic: {
        p.op = world::nextLogicOp(p.op);
        p.on = false; // re-read next time it is looked at
        return m_table.find(p);
    }
    default: return world::kInvalidBlock;
    }
}

void CircuitSim::set(Ctx& cx, ivec3 v, BlockId b, bool wake) {
    if (b == world::kInvalidBlock || !cx.world.hasChunk(world::chunkOf(v)) || cx.world.getBlock(v) == b)
        return;
    cx.world.setBlock(v, b);
    cx.edits.push_back({v, b, net::kInvalidPlayer});
    if (wake)
        m_dirty.insert(v);
}

void CircuitSim::scheduleLogic(ivec3 v, net::Tick due) {
    auto it = m_logicDue.find(v);
    if (it != m_logicDue.end()) {
        if (it->second <= due)
            return;
        auto old = m_logic.find(it->second);
        if (old != m_logic.end()) {
            old->second.erase(v);
            if (old->second.empty())
                m_logic.erase(old);
        }
    }
    m_logicDue[v] = due;
    m_logic[due].insert(v);
}

bool CircuitSim::sourceOn(const world::World& world, ivec3 from, ivec3 at) const {
    if (!world.hasChunk(world::chunkOf(at)))
        return false;
    const CircuitPart& p = m_table.part(world.getBlock(at));
    if (isSource(p.kind))
        return p.on;
    if (p.kind == CircuitKind::Logic)
        return p.on && at + world::facingOffset(p.facing) == from;
    return false;
}

bool CircuitSim::powered(const world::World& world, ivec3 v) const {
    for (const ivec3& d : kSides6) {
        const ivec3 n = v + d;
        if (!world.hasChunk(world::chunkOf(n)))
            continue;
        const CircuitPart& p = m_table.part(world.getBlock(n));
        if (isSource(p.kind) && p.on)
            return true;
        if (p.kind == CircuitKind::Logic && p.on && n + world::facingOffset(p.facing) == v)
            return true;
        if (p.kind == CircuitKind::Wire && p.on && d.y >= 0) // beside it, or lying on top of it
            return true;
    }
    return false;
}

void CircuitSim::processDirty(Ctx& cx, ivec3 v, std::set<ivec3, VoxelLess>& wires, std::set<ivec3, VoxelLess>& users) {
    world::World& w = cx.world;
    if (!w.hasChunk(world::chunkOf(v)))
        return;
    // This cell's own bookkeeping.
    const BlockId here = w.getBlock(v);
    const CircuitPart& hp = m_table.part(here);
    if (hp.kind != CircuitKind::Hopper) {
        m_hoppers.erase(v);
        m_lockedHoppers.erase(v);
    } else {
        m_hoppers.insert(v);
    }
    if (hp.kind != CircuitKind::Button || !hp.on)
        m_buttons.erase(v);
    else if (!m_buttons.contains(v))
        m_buttons[v] = cx.now + m_params.buttonTicks;
    if (hp.kind == CircuitKind::PressurePlate) {
        m_plateCells.insert(v);
        if (hp.on && !m_plates.contains(v))
            m_plates[v] = cx.now;
    } else {
        m_plateCells.erase(v);
    }
    if (hp.kind == CircuitKind::PistonHead) {
        const ivec3 d = world::pointOffset(hp.facing, hp.pitch);
        const ivec3 b = v - d;
        if (w.hasChunk(world::chunkOf(b))) {
            const CircuitPart& bp = m_table.part(w.getBlock(b));
            if (bp.kind != CircuitKind::Piston || !bp.on || bp.sticky != hp.sticky || bp.facing != hp.facing ||
                bp.pitch != hp.pitch) {
                set(cx, v, world::kAir, true); // a head without its piston
                return;
            }
        }
    }
    if (hp.kind == CircuitKind::Piston && hp.on) {
        const ivec3 f = v + world::pointOffset(hp.facing, hp.pitch);
        if (w.hasChunk(world::chunkOf(f))) {
            const CircuitPart& fp = m_table.part(w.getBlock(f));
            if (fp.kind != CircuitKind::PistonHead || fp.sticky != hp.sticky || fp.facing != hp.facing ||
                fp.pitch != hp.pitch) {
                set(cx, v, m_table.withOn(here, false), true); // its head was broken off
                return;
            }
        }
    }

    for (i32 dy = -1; dy <= 1; ++dy)
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                const ivec3 c = v + ivec3(dx, dy, dz);
                if (!w.hasChunk(world::chunkOf(c)))
                    continue;
                const BlockId b = w.getBlock(c);
                const CircuitPart& p = m_table.part(b);
                if (p.kind == CircuitKind::None)
                    continue;
                // Wires, levers, buttons and plates lie on a block: without it they break.
                if (onFloor(p.kind) && (c == v || c == v + ivec3(0, 1, 0))) {
                    const ivec3 below = c - ivec3(0, 1, 0);
                    if (w.hasChunk(world::chunkOf(below)) && !m_registry.isSolid(w.getBlock(below))) {
                        if (cx.hooks.breakBlock)
                            cx.hooks.breakBlock(c, b);
                        else
                            set(cx, c, world::kAir, true);
                        continue;
                    }
                }
                if (p.kind == CircuitKind::Wire)
                    wires.insert(c);
                else if (p.kind == CircuitKind::Logic)
                    scheduleLogic(c, cx.now + m_params.logicDelayTicks);
                else if (isUser(p.kind))
                    users.insert(c);
            }
}

void CircuitSim::powerNetwork(Ctx& cx, ivec3 seed, std::unordered_set<ivec3, CircuitVoxelHash>& seen,
                              std::set<ivec3, VoxelLess>& users) {
    world::World& w = cx.world;
    std::vector<ivec3> net;
    std::deque<ivec3> open{seed};
    seen.insert(seed);
    bool on = false;
    bool capped = false;
    while (!open.empty()) {
        const ivec3 c = open.front();
        open.pop_front();
        net.push_back(c);
        for (const ivec3& h : kFlat4) {
            on = on || sourceOn(w, c, c + h);
            for (i32 dy = -1; dy <= 1; ++dy) {
                const ivec3 n = c + h + ivec3(0, dy, 0);
                if (seen.contains(n) || !w.hasChunk(world::chunkOf(n)) ||
                    m_table.kind(w.getBlock(n)) != CircuitKind::Wire)
                    continue;
                if (net.size() + open.size() >= m_params.maxNetworkWires) {
                    capped = true;
                    continue;
                }
                seen.insert(n);
                open.push_back(n);
            }
        }
        on = on || sourceOn(w, c, c - ivec3(0, 1, 0));
    }
    if (capped)
        DC_LOG_WARN("circuits: a wire network reached {} wires; the rest is not powered from here",
                    m_params.maxNetworkWires);
    for (const ivec3& c : net) {
        set(cx, c, m_table.withOn(w.getBlock(c), on), false);
        for (const ivec3& h : kFlat4) {
            const ivec3 n = c + h;
            if (!w.hasChunk(world::chunkOf(n)))
                continue;
            const CircuitKind k = m_table.kind(w.getBlock(n));
            if (isUser(k))
                users.insert(n);
            else if (k == CircuitKind::Logic)
                scheduleLogic(n, cx.now + m_params.logicDelayTicks);
        }
        const ivec3 below = c - ivec3(0, 1, 0);
        if (w.hasChunk(world::chunkOf(below)) && isUser(m_table.kind(w.getBlock(below))))
            users.insert(below);
    }
}

void CircuitSim::evaluateLogic(Ctx& cx, ivec3 v) {
    world::World& w = cx.world;
    if (!w.hasChunk(world::chunkOf(v)))
        return;
    const BlockId b = w.getBlock(v);
    const CircuitPart& p = m_table.part(b);
    if (p.kind != CircuitKind::Logic)
        return;
    std::array<ivec3, 3> sides{};
    const u32 n = world::logicInputSides(p.op, p.facing, sides);
    u32 connected = 0, on = 0;
    for (u32 i = 0; i < n; ++i) {
        const ivec3 c = v + sides[i];
        if (!w.hasChunk(world::chunkOf(c)))
            continue;
        const CircuitPart& q = m_table.part(w.getBlock(c));
        const bool feeds = q.kind == CircuitKind::Wire || isSource(q.kind) ||
                           (q.kind == CircuitKind::Logic && c + world::facingOffset(q.facing) == v);
        if (!feeds)
            continue;
        ++connected;
        on += q.on ? 1u : 0u;
    }
    const bool out = world::logicOutput(p.op, connected, on);
    if (out != p.on)
        set(cx, v, m_table.withOn(b, out), true);
}

bool CircuitSim::emptyFor(const world::World&, BlockId b) const {
    return b == world::kAir || world::isPureFluid(m_registry.info(b));
}

bool CircuitSim::movable(Ctx& cx, ivec3 v, BlockId b) const {
    const world::BlockInfo& info = m_registry.info(b);
    if (info.hardness < 0.0f)
        return false;
    const CircuitPart& p = m_table.part(b);
    if (p.kind == CircuitKind::PistonHead || p.kind == CircuitKind::Door || p.kind == CircuitKind::Hopper ||
        (p.kind == CircuitKind::Piston && p.on))
        return false;
    return !(cx.hooks.immovable && cx.hooks.immovable(v, b));
}

bool CircuitSim::extend(Ctx& cx, ivec3 v, const CircuitPart& p) {
    world::World& w = cx.world;
    const ivec3 d = world::pointOffset(p.facing, p.pitch);
    std::vector<ivec3> chain;
    ivec3 c = v + d;
    for (;;) {
        if (!w.hasChunk(world::chunkOf(c)))
            return false;
        const BlockId b = w.getBlock(c);
        if (emptyFor(w, b))
            break;
        const world::BlockInfo& info = m_registry.info(b);
        if (!info.solid) { // plants, wires, open doors: crushed out of the way
            if (info.hardness < 0.0f || (cx.hooks.immovable && cx.hooks.immovable(c, b)))
                return false;
            if (cx.hooks.breakBlock)
                cx.hooks.breakBlock(c, b);
            else
                set(cx, c, world::kAir, true);
            if (!emptyFor(w, w.getBlock(c)))
                return false;
            break;
        }
        if (!movable(cx, c, b) || chain.size() >= world::kPistonPushLimit)
            return false;
        chain.push_back(c);
        c += d;
    }
    std::vector<ivec3> dests;
    for (usize i = chain.size(); i-- > 0;) {
        set(cx, chain[i] + d, w.getBlock(chain[i]), true);
        dests.push_back(chain[i] + d);
    }
    CircuitPart head;
    head.kind = CircuitKind::PistonHead;
    head.facing = p.facing;
    head.pitch = p.pitch;
    head.sticky = p.sticky;
    set(cx, v + d, m_table.find(head), true);
    set(cx, v, m_table.withOn(w.getBlock(v), true), true);
    dests.push_back(v + d);
    if (cx.hooks.pushBodies)
        cx.hooks.pushBodies(dests, d);
    return true;
}

void CircuitSim::retract(Ctx& cx, ivec3 v, const CircuitPart& p) {
    world::World& w = cx.world;
    const ivec3 d = world::pointOffset(p.facing, p.pitch);
    const ivec3 front = v + d;
    set(cx, v, m_table.withOn(w.getBlock(v), false), true);
    if (!w.hasChunk(world::chunkOf(front)))
        return;
    const CircuitPart& hp = m_table.part(w.getBlock(front));
    if (hp.kind != CircuitKind::PistonHead)
        return;
    set(cx, front, world::kAir, true);
    if (!p.sticky)
        return;
    const ivec3 pull = front + d;
    if (!w.hasChunk(world::chunkOf(pull)))
        return;
    const BlockId b = w.getBlock(pull);
    if (emptyFor(w, b) || !m_registry.isSolid(b) || !movable(cx, pull, b))
        return;
    set(cx, front, b, true);
    set(cx, pull, world::kAir, true);
}

void CircuitSim::evaluateUser(Ctx& cx, ivec3 v) {
    world::World& w = cx.world;
    if (!w.hasChunk(world::chunkOf(v)))
        return;
    const BlockId b = w.getBlock(v);
    const CircuitPart& p = m_table.part(b);
    switch (p.kind) {
    case CircuitKind::Lamp: set(cx, v, m_table.withOn(b, powered(w, v)), false); break;
    case CircuitKind::Hopper:
        if (powered(w, v))
            m_lockedHoppers.insert(v);
        else
            m_lockedHoppers.erase(v);
        break;
    case CircuitKind::Piston: {
        const bool on = powered(w, v);
        if (on && !p.on)
            extend(cx, v, p);
        else if (!on && p.on)
            retract(cx, v, p);
        break;
    }
    case CircuitKind::Door: {
        const std::optional<world::DoorPart> dp = m_doors.part(b);
        if (!dp)
            break;
        const ivec3 bottom = dp->top ? v - ivec3(0, 1, 0) : v;
        const bool on = powered(w, bottom) || powered(w, bottom + ivec3(0, 1, 0));
        auto it = m_doorPower.find(bottom);
        const bool known = it != m_doorPower.end();
        // Only a change in power moves a door, so doors opened by hand stay
        // as they are until the power changes.
        if ((known && it->second != on) || (!known && on)) {
            if (cx.hooks.setDoor)
                cx.hooks.setDoor(bottom, on);
        }
        m_doorPower[bottom] = on;
        break;
    }
    default: break;
    }
}

void CircuitSim::step(world::World& world, net::Tick now, std::span<const world::Aabb> bodies,
                      const CircuitHooks& hooks, std::vector<net::BlockEdit>& edits) {
    if (!enabled())
        return;
    Ctx cx{world, now, hooks, edits};

    // 1. Buttons spring back; plates follow whatever stands on them.
    for (auto it = m_buttons.begin(); it != m_buttons.end();) {
        if (it->second > now) {
            ++it;
            continue;
        }
        const ivec3 v = it->first;
        it = m_buttons.erase(it);
        if (world.hasChunk(world::chunkOf(v))) {
            const BlockId b = world.getBlock(v);
            if (m_table.kind(b) == CircuitKind::Button)
                set(cx, v, m_table.withOn(b, false), true);
        }
    }
    std::set<ivec3, VoxelLess> stood;
    for (const world::Aabb& box : bodies) {
        const i32 y = static_cast<i32>(std::floor(box.min.y + 0.05f));
        const i32 x0 = static_cast<i32>(std::floor(box.min.x)), x1 = static_cast<i32>(std::floor(box.max.x - 1e-4f));
        const i32 z0 = static_cast<i32>(std::floor(box.min.z)), z1 = static_cast<i32>(std::floor(box.max.z - 1e-4f));
        for (i32 z = z0; z <= z1; ++z)
            for (i32 x = x0; x <= x1; ++x) {
                const ivec3 c(x, y, z);
                if (world.hasChunk(world::chunkOf(c)) && m_table.kind(world.getBlock(c)) == CircuitKind::PressurePlate)
                    stood.insert(c);
            }
    }
    for (const ivec3& c : stood) {
        m_plates[c] = now;
        set(cx, c, m_table.withOn(world.getBlock(c), true), true);
    }
    for (auto it = m_plates.begin(); it != m_plates.end();) {
        const ivec3 v = it->first;
        const bool loaded = world.hasChunk(world::chunkOf(v));
        const BlockId b = loaded ? world.getBlock(v) : world::kAir;
        if (!loaded || m_table.kind(b) != CircuitKind::PressurePlate) {
            it = m_plates.erase(it);
            continue;
        }
        if (now - it->second >= m_params.plateHoldTicks) {
            set(cx, v, m_table.withOn(b, false), true);
            it = m_plates.erase(it);
            continue;
        }
        ++it;
    }

    // 2. Logic blocks due now.
    while (!m_logic.empty() && m_logic.begin()->first <= now) {
        const std::set<ivec3, VoxelLess> due = std::move(m_logic.begin()->second);
        m_logic.erase(m_logic.begin());
        for (const ivec3& v : due) {
            m_logicDue.erase(v);
            evaluateLogic(cx, v);
        }
    }

    // 3. Dirty cells: support, networks, then the things they power.
    if (m_dirty.empty())
        return;
    const std::set<ivec3, VoxelLess> dirty = std::move(m_dirty);
    m_dirty.clear();
    std::set<ivec3, VoxelLess> wires, users;
    for (const ivec3& v : dirty)
        processDirty(cx, v, wires, users);
    std::unordered_set<ivec3, CircuitVoxelHash> seen;
    for (const ivec3& v : wires)
        if (!seen.contains(v) && world.hasChunk(world::chunkOf(v)) &&
            m_table.kind(world.getBlock(v)) == CircuitKind::Wire)
            powerNetwork(cx, v, seen, users);
    for (const ivec3& v : users)
        evaluateUser(cx, v);
}

} // namespace dc::sim
