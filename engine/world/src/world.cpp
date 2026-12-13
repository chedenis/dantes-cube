// WS0 reference implementation (hash map of chunks + dirty set). WS2 owns this
// file and may change the internals freely behind world.hpp.

#include "dc/world/world.hpp"

#include <unordered_map>
#include <unordered_set>

#include "dc/core/profile.hpp"

namespace dc::world {

struct World::Impl {
    std::unordered_map<ChunkCoord, ChunkData, ChunkCoordHash> chunks;
    std::unordered_set<ChunkCoord, ChunkCoordHash> dirtySet;
    std::vector<ChunkCoord> dirtyOrder;

    void markDirty(ChunkCoord c) {
        if (dirtySet.insert(c).second)
            dirtyOrder.push_back(c);
    }
};

World::World(const BlockRegistry& registry) : m_registry(&registry), m_impl(std::make_unique<Impl>()) {}
World::~World() = default;
World::World(World&&) noexcept = default;
World& World::operator=(World&&) noexcept = default;

BlockId World::getBlock(ivec3 voxel) const {
    auto it = m_impl->chunks.find(chunkOf(voxel));
    return it == m_impl->chunks.end() ? kAir : it->second.get(localOf(voxel));
}

bool World::setBlock(ivec3 voxel, BlockId id) {
    const ChunkCoord c = chunkOf(voxel);
    auto it = m_impl->chunks.find(c);
    if (it == m_impl->chunks.end())
        return false;
    const ivec3 l = localOf(voxel);
    if (it->second.get(l) == id)
        return true;
    it->second.set(l, id);
    m_impl->markDirty(c);
    // Border voxels change neighbours' meshes too (faces and AO).
    for (i32 axis = 0; axis < 3; ++axis) {
        if (l[axis] == 0 || l[axis] == kChunkMask) {
            ivec3 n = c.v;
            n[axis] += l[axis] == 0 ? -1 : 1;
            if (m_impl->chunks.contains(ChunkCoord{n}))
                m_impl->markDirty(ChunkCoord{n});
        }
    }
    return true;
}

std::optional<RayHit> World::raycast(const Ray& ray, f32 maxDistance) const {
    return raycastVoxels(
        ray, maxDistance, [&](ivec3 v) { return getBlock(v) != kAir; }, [&](ivec3 v) { return getBlock(v); });
}

bool World::hasChunk(ChunkCoord c) const { return m_impl->chunks.contains(c); }

const ChunkData* World::findChunk(ChunkCoord c) const {
    auto it = m_impl->chunks.find(c);
    return it == m_impl->chunks.end() ? nullptr : &it->second;
}

void World::insertChunk(ChunkCoord c, ChunkData data) {
    m_impl->chunks.insert_or_assign(c, std::move(data));
    m_impl->markDirty(c);
    for (u32 f = 0; f < kFaceCount; ++f) {
        ChunkCoord n{c.v + faceNormal(static_cast<Face>(f))};
        if (m_impl->chunks.contains(n))
            m_impl->markDirty(n);
    }
}

std::optional<ChunkData> World::removeChunk(ChunkCoord c) {
    auto it = m_impl->chunks.find(c);
    if (it == m_impl->chunks.end())
        return std::nullopt;
    ChunkData data = std::move(it->second);
    m_impl->chunks.erase(it);
    return data;
}

usize World::chunkCount() const { return m_impl->chunks.size(); }

void World::forEachChunk(const std::function<void(ChunkCoord, const ChunkData&)>& fn) const {
    for (const auto& [c, d] : m_impl->chunks)
        fn(c, d);
}

ChunkNeighborhood World::gatherNeighborhood(ChunkCoord c) const {
    DC_PROFILE_ZONE();
    ChunkNeighborhood n;
    n.coord = c;
    if (const ChunkData* centre = findChunk(c))
        n.centerRevision = centre->revision();
    // Simple and slow on purpose; WS2/WS3 optimise (copy whole rows per neighbour).
    const ivec3 o = c.origin();
    for (i32 y = -1; y <= kChunkSize; ++y)
        for (i32 z = -1; z <= kChunkSize; ++z)
            for (i32 x = -1; x <= kChunkSize; ++x)
                n.set(x, y, z, getBlock(o + ivec3(x, y, z)));
    return n;
}

void World::drainDirty(std::vector<ChunkCoord>& out) {
    for (const ChunkCoord& c : m_impl->dirtyOrder)
        if (m_impl->chunks.contains(c))
            out.push_back(c);
    m_impl->dirtyOrder.clear();
    m_impl->dirtySet.clear();
}

usize World::dirtyCount() const { return m_impl->dirtyOrder.size(); }

} // namespace dc::world
