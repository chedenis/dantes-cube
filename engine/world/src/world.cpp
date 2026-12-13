// WS2: chunk map, block get/set, dirty queue and neighbourhood gather.
//
// Chunks live in a node-based hash map (stable addresses, so a one-entry
// lookup cache is safe). Dirty tracking is a flag per chunk plus an ordered
// vector, so marking a chunk dirty never allocates once the vector has grown.

#include "dc/world/world.hpp"

#include "dc/world/fluid.hpp"

#include <algorithm>
#include <array>
#include <unordered_map>

#include "dc/core/assert.hpp"
#include "dc/core/profile.hpp"

namespace dc::world {

struct World::Impl {
    struct Entry {
        ChunkData data;
        bool dirty = false;
    };
    std::unordered_map<ChunkCoord, Entry, ChunkCoordHash> chunks;
    std::vector<ChunkCoord> dirtyOrder; // may hold stale coords; the flag is the truth
    usize dirtyCount = 0;

    // Last chunk looked up (getBlock is called in tight loops: raycasts, physics).
    mutable ChunkCoord cacheCoord{};
    mutable Entry* cacheEntry = nullptr;

    Entry* find(ChunkCoord c) const {
        if (cacheEntry && cacheCoord == c)
            return cacheEntry;
        auto it = chunks.find(c);
        if (it == chunks.end())
            return nullptr;
        cacheCoord = c;
        cacheEntry = const_cast<Entry*>(&it->second);
        return cacheEntry;
    }

    void markDirty(Entry& e, ChunkCoord c) {
        if (e.dirty)
            return;
        e.dirty = true;
        ++dirtyCount;
        dirtyOrder.push_back(c);
    }
    void markDirtyIfLoaded(ChunkCoord c) {
        if (Entry* e = find(c))
            markDirty(*e, c);
    }
};

World::World(const BlockRegistry& registry) : m_registry(&registry), m_impl(std::make_unique<Impl>()) {}
World::~World() = default;
World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;

BlockId World::getBlock(ivec3 voxel) const {
    const Impl::Entry* e = m_impl->find(chunkOf(voxel));
    return e ? e->data.get(localIndex(localOf(voxel))) : kAir;
}

bool World::setBlock(ivec3 voxel, BlockId id) {
    DC_ASSERT(id < m_registry->size());
    const ChunkCoord c = chunkOf(voxel);
    Impl::Entry* e = m_impl->find(c);
    if (!e)
        return false;
    const ivec3 l = localOf(voxel);
    const u32 index = localIndex(l);
    if (e->data.get(index) == id)
        return true;
    e->data.set(index, id);
    m_impl->markDirty(*e, c);
    // Border voxels change neighbours' meshes too (faces and AO), including the
    // edge and corner neighbours that ChunkNeighborhood copies.
    ivec3 lo{0}, hi{0};
    for (int a = 0; a < 3; ++a) {
        lo[a] = l[a] == 0 ? -1 : 0;
        hi[a] = l[a] == kChunkMask ? 1 : 0;
    }
    for (i32 dy = lo.y; dy <= hi.y; ++dy)
        for (i32 dz = lo.z; dz <= hi.z; ++dz)
            for (i32 dx = lo.x; dx <= hi.x; ++dx)
                if (dx | dy | dz)
                    m_impl->markDirtyIfLoaded(ChunkCoord{c.v + ivec3(dx, dy, dz)});
    return true;
}

std::optional<RayHit> World::raycast(const Ray& ray, f32 maxDistance) const {
    return raycastVoxels(
        ray, maxDistance,
        [&](ivec3 v) {
            const BlockId b = getBlock(v);
            return b != kAir && !isPureFluid(m_registry->info(b)); // rays pass through water and lava
        },
        [&](ivec3 v) { return getBlock(v); });
}

bool World::hasChunk(ChunkCoord c) const { return m_impl->find(c) != nullptr; }

const ChunkData* World::findChunk(ChunkCoord c) const {
    const Impl::Entry* e = m_impl->find(c);
    return e ? &e->data : nullptr;
}

void World::insertChunk(ChunkCoord c, ChunkData data) {
    auto [it, inserted] = m_impl->chunks.try_emplace(c);
    it->second.data = std::move(data);
    m_impl->markDirty(it->second, c);
    for (u32 f = 0; f < kFaceCount; ++f)
        m_impl->markDirtyIfLoaded(ChunkCoord{c.v + faceNormal(static_cast<Face>(f))});
}

std::optional<ChunkData> World::removeChunk(ChunkCoord c) {
    auto it = m_impl->chunks.find(c);
    if (it == m_impl->chunks.end())
        return std::nullopt;
    if (it->second.dirty)
        --m_impl->dirtyCount;
    ChunkData data = std::move(it->second.data);
    if (m_impl->cacheEntry == &it->second)
        m_impl->cacheEntry = nullptr;
    m_impl->chunks.erase(it);
    return data;
}

usize World::chunkCount() const { return m_impl->chunks.size(); }

void World::forEachChunk(const std::function<void(ChunkCoord, const ChunkData&)>& fn) const {
    for (const auto& [c, e] : m_impl->chunks)
        fn(c, e.data);
}

ChunkNeighborhood World::gatherNeighborhood(ChunkCoord c) const {
    DC_PROFILE_ZONE();
    ChunkNeighborhood n;
    n.coord = c;
    constexpr i32 S = kChunkSize;

    // Centre: expand once, then copy 32-voxel rows.
    if (const Impl::Entry* centre = m_impl->find(c)) {
        n.centerRevision = centre->data.revision();
        thread_local std::array<BlockId, kChunkVolume> dense;
        centre->data.copyTo(dense);
        for (i32 y = 0; y < S; ++y)
            for (i32 z = 0; z < S; ++z)
                std::copy_n(dense.data() + localIndex(0, y, z), S, n.blocks.data() + ChunkNeighborhood::index(0, y, z));
    }

    // The 26 neighbours each contribute a face slab, an edge row or a corner voxel.
    for (i32 dy = -1; dy <= 1; ++dy)
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx) {
                if (!(dx | dy | dz))
                    continue;
                const Impl::Entry* e = m_impl->find(ChunkCoord{c.v + ivec3(dx, dy, dz)});
                if (!e)
                    continue; // stays air
                // Range in the neighbourhood's coordinates, and the matching local offset.
                const ivec3 d{dx, dy, dz};
                ivec3 from, to;
                for (int a = 0; a < 3; ++a) {
                    from[a] = d[a] < 0 ? -1 : d[a] > 0 ? S : 0;
                    to[a] = d[a] < 0 ? -1 : d[a] > 0 ? S : S - 1;
                }
                const ivec3 shift = -d * S; // neighbourhood coord + shift = neighbour-local coord
                const ChunkData& data = e->data;
                if (data.isUniform()) {
                    const BlockId id = data.get(0u);
                    for (i32 y = from.y; y <= to.y; ++y)
                        for (i32 z = from.z; z <= to.z; ++z)
                            for (i32 x = from.x; x <= to.x; ++x)
                                n.set(x, y, z, id);
                    continue;
                }
                for (i32 y = from.y; y <= to.y; ++y)
                    for (i32 z = from.z; z <= to.z; ++z)
                        for (i32 x = from.x; x <= to.x; ++x)
                            n.set(x, y, z, data.get(localIndex(ivec3(x, y, z) + shift)));
            }
    return n;
}

void World::drainDirty(std::vector<ChunkCoord>& out) {
    for (const ChunkCoord& c : m_impl->dirtyOrder) {
        auto it = m_impl->chunks.find(c);
        if (it != m_impl->chunks.end() && it->second.dirty) {
            it->second.dirty = false;
            out.push_back(c);
        }
    }
    m_impl->dirtyOrder.clear(); // keeps capacity
    m_impl->dirtyCount = 0;
}

usize World::dirtyCount() const { return m_impl->dirtyCount; }

} // namespace dc::world
