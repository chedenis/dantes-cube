// Server-authoritative water and lava flow. See fluid_sim.hpp for the rules.

#include "fluid_sim.hpp"

#include <algorithm>
#include <array>

#include "dc/core/profile.hpp"

namespace dc::sim {

using world::BlockId;
using world::Fluid;
using world::kAir;

namespace {

constexpr std::array<ivec3, 4> kSide = {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)};
constexpr ivec3 kUp(0, 1, 0);
constexpr ivec3 kDown(0, -1, 0);
constexpr net::Tick kUnloadedRetryTicks = 20; // a neighbour chunk is missing: look again later

u64 voxelKey(ivec3 v) {
    constexpr u64 m = (u64{1} << 21) - 1;
    return ((static_cast<u64>(static_cast<u32>(v.x)) & m) << 42) |
           ((static_cast<u64>(static_cast<u32>(v.y)) & m) << 21) | (static_cast<u64>(static_cast<u32>(v.z)) & m);
}

bool lexLess(ivec3 a, ivec3 b) {
    if (a.x != b.x)
        return a.x < b.x;
    if (a.y != b.y)
        return a.y < b.y;
    return a.z < b.z;
}

} // namespace

bool FluidSim::Entry::operator<(const Entry& o) const {
    if (due != o.due)
        return due < o.due;
    if (chunk != o.chunk)
        return lexLess(chunk, o.chunk);
    return index < o.index;
}

FluidSim::FluidSim(const world::BlockRegistry& registry)
    : m_registry(registry), m_blocks(world::findFluidBlocks(registry)) {
    auto id = [&](const char* n) { return registry.find(n).value_or(world::kInvalidBlock); };
    m_stone = id("stone");
    m_obsidian = id("obsidian");
    m_cobblestone = id("cobblestone");
    if (m_obsidian == world::kInvalidBlock)
        m_obsidian = m_stone;
    if (m_cobblestone == world::kInvalidBlock)
        m_cobblestone = m_stone;

    m_cells.resize(registry.size());
    for (usize i = 0; i < registry.size(); ++i) {
        const world::BlockInfo& info = registry.info(static_cast<BlockId>(i));
        Cell& c = m_cells[i];
        c.fluid = info.fluid;
        if (c.fluid == Fluid::None)
            continue;
        c.level = std::max<u8>(1, info.fluidLevel);
        c.source = info.fluidSource;
        c.permanent = !world::isPureFluid(info);
        if (c.permanent)
            c.source = true;
        c.falling = static_cast<BlockId>(i) == m_blocks.of(c.fluid).falling;
    }
}

FluidSim::Cell FluidSim::cellOf(BlockId b) const {
    return b < m_cells.size() ? m_cells[b] : Cell{};
}

bool FluidSim::isOpen(BlockId b) const {
    return b == kAir;
}

void FluidSim::schedule(ivec3 v, net::Tick due) {
    const u64 key = voxelKey(v);
    const world::ChunkCoord c = world::chunkOf(v);
    const u32 index = world::localIndex(world::localOf(v));
    auto [it, inserted] = m_scheduled.try_emplace(key, due);
    if (!inserted) {
        if (it->second <= due)
            return;
        m_queue.erase(Entry{it->second, c.v, index});
        it->second = due;
    }
    m_queue.insert(Entry{due, c.v, index});
}

void FluidSim::scheduleAround(const world::World& world, ivec3 v, net::Tick now) {
    auto wake = [&](ivec3 p) {
        const Cell c = cellOf(world.getBlock(p));
        if (c.fluid != Fluid::None)
            schedule(p, now + world::flowTicks(c.fluid));
    };
    wake(v);
    wake(v + kUp);
    wake(v + kDown);
    for (const ivec3& d : kSide)
        wake(v + d);
}

void FluidSim::onBlockChanged(const world::World& world, ivec3 v, net::Tick now) {
    if (enabled())
        scheduleAround(world, v, now);
}

void FluidSim::onChunkLoaded(const world::World& world, world::ChunkCoord coord, net::Tick now) {
    if (!enabled())
        return;
    DC_PROFILE_ZONE();
    const world::ChunkData* data = world.findChunk(coord);
    if (!data)
        return;
    const ivec3 o = coord.origin();
    constexpr i32 N = world::kChunkSize;

    // Fluid inside this chunk next to open space it can flow into (sideways or down).
    const BlockId first = data->get(0u);
    const bool uniform = data->isUniform();
    if (!uniform || cellOf(first).fluid != Fluid::None) {
        static thread_local std::vector<BlockId> dense(world::kChunkVolume);
        data->copyTo(dense);
        auto at = [&](i32 x, i32 y, i32 z) -> BlockId {
            if (x >= 0 && x < N && y >= 0 && y < N && z >= 0 && z < N)
                return dense[world::localIndex(ivec3(x, y, z))];
            return world.getBlock(o + ivec3(x, y, z)); // border: the neighbour chunk (air if unloaded)
        };
        for (i32 y = 0; y < N; ++y)
            for (i32 z = 0; z < N; ++z)
                for (i32 x = 0; x < N; ++x) {
                    const Cell c = cellOf(dense[world::localIndex(ivec3(x, y, z))]);
                    if (c.fluid == Fluid::None)
                        continue;
                    bool exposed = false;
                    // Unloaded neighbours read as air; only real (loaded) open space counts.
                    auto open = [&](i32 nx, i32 ny, i32 nz) {
                        const ivec3 p = o + ivec3(nx, ny, nz);
                        const bool inside = nx >= 0 && nx < N && ny >= 0 && ny < N && nz >= 0 && nz < N;
                        if (!inside && !world.hasChunk(world::chunkOf(p)))
                            return false;
                        const BlockId b = at(nx, ny, nz);
                        const Cell n = cellOf(b);
                        return isOpen(b) || (n.fluid != Fluid::None && n.fluid != c.fluid);
                    };
                    exposed = open(x, y - 1, z) || open(x + 1, y, z) || open(x - 1, y, z) || open(x, y, z + 1) ||
                              open(x, y, z - 1);
                    if (exposed)
                        schedule(o + ivec3(x, y, z), now + world::flowTicks(c.fluid));
                }
    }

    // Fluid in loaded neighbours whose open side is this chunk (they can flow
    // down or sideways into it, never up).
    for (i32 axis = 0; axis < 3; ++axis)
        for (i32 sign = -1; sign <= 1; sign += 2) {
            if (axis == 1 && sign < 0)
                continue; // the chunk below cannot flow up into this one
            ivec3 dir(0);
            dir[axis] = sign;
            const world::ChunkCoord nc(coord.v + dir);
            const world::ChunkData* nd = world.findChunk(nc);
            if (!nd || (nd->isUniform() && cellOf(nd->get(0u)).fluid == Fluid::None))
                continue;
            const int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
            for (i32 i = 0; i < N; ++i)
                for (i32 j = 0; j < N; ++j) {
                    ivec3 mine(0);
                    mine[axis] = sign > 0 ? N - 1 : 0;
                    mine[a1] = i;
                    mine[a2] = j;
                    ivec3 theirs = mine;
                    theirs[axis] = sign > 0 ? 0 : N - 1;
                    const Cell c = cellOf(nd->get(theirs));
                    if (c.fluid == Fluid::None)
                        continue;
                    const BlockId b = data->get(mine);
                    const Cell m = cellOf(b);
                    if (isOpen(b) || (m.fluid != Fluid::None && m.fluid != c.fluid))
                        schedule(nc.origin() + theirs, now + world::flowTicks(c.fluid));
                }
        }
}

void FluidSim::onChunkUnloaded(world::ChunkCoord c) {
    // Entries of one chunk are scattered over due ticks; the chunk is rarely
    // busy, so a linear sweep is fine (it only runs on unload).
    for (auto it = m_queue.begin(); it != m_queue.end();) {
        if (it->chunk == c.v) {
            m_scheduled.erase(voxelKey(c.origin() + world::localFromIndex(it->index)));
            it = m_queue.erase(it);
        } else {
            ++it;
        }
    }
}

void FluidSim::set(world::World& world, ivec3 v, BlockId b, net::Tick now, std::vector<net::BlockEdit>& edits) {
    if (world.getBlock(v) == b || !world.setBlock(v, b))
        return;
    edits.push_back({v, b, net::kInvalidPlayer});
    scheduleAround(world, v, now);
}

bool FluidSim::canPass(const world::World& world, ivec3 v, Fluid fluid) const {
    const BlockId b = world.getBlock(v);
    const Cell c = cellOf(b);
    return isOpen(b) || (c.fluid == fluid && !c.source);
}

u32 FluidSim::spreadDirections(const world::World& world, ivec3 v, Fluid fluid) const {
    // Breadth-first over the horizontal plane, remembering the first step of
    // each path; the directions whose paths reach a drop soonest win.
    const i32 reach = fluid == Fluid::Lava ? 2 : 4;
    struct Node {
        ivec3 p;
        u32 dirs; // first-step directions reaching p at this depth
    };
    std::array<Node, 96> frontier{}, next{};
    usize nf = 0;
    std::array<ivec3, 128> seen{};
    usize nseen = 0;
    auto visited = [&](ivec3 p) {
        for (usize i = 0; i < nseen; ++i)
            if (seen[i] == p)
                return true;
        return false;
    };
    seen[nseen++] = v;
    for (u32 d = 0; d < 4; ++d) {
        const ivec3 p = v + kSide[d];
        if (canPass(world, p, fluid)) {
            frontier[nf++] = {p, 1u << d};
            seen[nseen++] = p;
        }
    }
    for (i32 depth = 1; depth <= reach && nf > 0; ++depth) {
        u32 found = 0;
        for (usize i = 0; i < nf; ++i)
            if (canPass(world, frontier[i].p + kDown, fluid))
                found |= frontier[i].dirs;
        if (found != 0)
            return found;
        usize nn = 0;
        for (usize i = 0; i < nf; ++i)
            for (const ivec3& d : kSide) {
                const ivec3 p = frontier[i].p + d;
                bool merged = false;
                for (usize k = 0; k < nn; ++k)
                    if (next[k].p == p) {
                        next[k].dirs |= frontier[i].dirs; // same depth via another first step
                        merged = true;
                    }
                if (merged || visited(p) || nn >= next.size() || nseen >= seen.size() || !canPass(world, p, fluid))
                    continue;
                next[nn++] = {p, frontier[i].dirs};
                seen[nseen++] = p;
            }
        frontier = next;
        nf = nn;
    }
    return 0;
}

void FluidSim::flowInto(world::World& world, ivec3 n, Fluid fluid, u8 level, bool falling, net::Tick now,
                        std::vector<net::BlockEdit>& edits) {
    const BlockId b = world.getBlock(n);
    const Cell c = cellOf(b);
    if (c.fluid != Fluid::None && c.fluid != fluid) {
        if (fluid == Fluid::Lava && !c.permanent)
            set(world, n, m_stone, now, edits); // lava poured onto water hardens
        else
            schedule(n, now + 1); // water reaching lava: the lava cell turns itself to stone
        return;
    }
    const BlockId id = falling ? m_blocks.of(fluid).falling : m_blocks.flowing(fluid, level);
    if (id != world::kInvalidBlock)
        set(world, n, id, now, edits);
}

void FluidSim::update(world::World& world, ivec3 v, net::Tick now, std::vector<net::BlockEdit>& edits) {
    // Never act on half-loaded surroundings: missing chunks read as air.
    const world::ChunkCoord home = world::chunkOf(v);
    const world::ChunkCoord around[6] = {world::chunkOf(v + kUp),      world::chunkOf(v + kDown),
                                         world::chunkOf(v + kSide[0]), world::chunkOf(v + kSide[1]),
                                         world::chunkOf(v + kSide[2]), world::chunkOf(v + kSide[3])};
    for (const world::ChunkCoord& c : around)
        if (!(c == home) && !world.hasChunk(c)) {
            schedule(v, now + kUnloadedRetryTicks);
            return;
        }

    BlockId b = world.getBlock(v);
    Cell c = cellOf(b);
    if (c.fluid == Fluid::None)
        return;
    const Fluid F = c.fluid;
    const world::FluidBlocks::Set& ids = m_blocks.of(F);
    const u8 maxL = world::maxFlow(F);

    // Lava touching water hardens.
    if (F == Fluid::Lava) {
        bool water = cellOf(world.getBlock(v + kUp)).fluid == Fluid::Water;
        for (const ivec3& d : kSide)
            water = water || cellOf(world.getBlock(v + d)).fluid == Fluid::Water;
        if (water) {
            set(world, v, c.source ? m_obsidian : m_cobblestone, now, edits);
            return;
        }
    }

    const BlockId belowId = world.getBlock(v + kDown);
    const Cell below = cellOf(belowId);

    // Flowing cells re-derive their level from what feeds them.
    if (!c.source) {
        BlockId want = kAir;
        if (cellOf(world.getBlock(v + kUp)).fluid == F) {
            want = ids.falling;
        } else {
            u8 best = 0;
            u32 sources = 0;
            for (const ivec3& d : kSide) {
                const Cell n = cellOf(world.getBlock(v + d));
                if (n.fluid != F)
                    continue;
                if (n.source)
                    ++sources;
                const u8 feed = (n.source || n.falling) ? maxL : static_cast<u8>(n.level - 1);
                best = std::max(best, feed);
            }
            const bool supported = !isOpen(belowId) && (below.fluid != F || below.source);
            if (F == Fluid::Water && sources >= 2 && supported)
                want = ids.source;
            else if (best >= 1)
                want = m_blocks.flowing(F, best);
        }
        if (want != b) {
            set(world, v, want, now, edits);
            if (want == kAir)
                return;
            b = want;
            c = cellOf(b);
        }
    }

    // Fall first.
    const bool belowTakes = isOpen(belowId) || (below.fluid == F && !below.source && !below.falling) ||
                            (below.fluid != Fluid::None && below.fluid != F);
    if (belowTakes) {
        flowInto(world, v + kDown, F, world::kFluidFull, true, now, edits);
        if (!c.source)
            return; // a falling stream does not also spread sideways
    }

    // Then spread sideways, one level weaker.
    const u8 spread = (c.source || c.falling) ? maxL : static_cast<u8>(c.level - 1);
    if (spread < 1)
        return;
    u32 accept = 0;
    for (u32 d = 0; d < 4; ++d) {
        const BlockId nb = world.getBlock(v + kSide[d]);
        const Cell n = cellOf(nb);
        if (isOpen(nb) || (n.fluid == F && !n.source && !n.falling && n.level < spread) ||
            (n.fluid != Fluid::None && n.fluid != F))
            accept |= 1u << d;
    }
    if (accept == 0)
        return;
    // Toward the nearest drop if there is one in reach (even when those cells
    // are already full), otherwise everywhere it can go.
    const u32 toDrop = spreadDirections(world, v, F);
    const u32 dirs = toDrop != 0 ? toDrop & accept : accept;
    for (u32 d = 0; d < 4; ++d)
        if (dirs & (1u << d))
            flowInto(world, v + kSide[d], F, spread, false, now, edits);
}

u32 FluidSim::step(world::World& world, net::Tick now, u32 budget, std::vector<net::BlockEdit>& edits) {
    if (!enabled())
        return 0;
    DC_PROFILE_ZONE();
    u32 stepped = 0;
    while (stepped < budget && !m_queue.empty() && m_queue.begin()->due <= now) {
        const Entry e = *m_queue.begin();
        m_queue.erase(m_queue.begin());
        const ivec3 v = world::ChunkCoord(e.chunk).origin() + world::localFromIndex(e.index);
        m_scheduled.erase(voxelKey(v));
        ++stepped;
        if (world.hasChunk(world::ChunkCoord(e.chunk)))
            update(world, v, now, edits);
    }
    return stepped;
}

} // namespace dc::sim
