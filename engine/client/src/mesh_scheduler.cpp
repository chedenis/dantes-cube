// Chunk mesh scheduling for the client (WS7). See mesh_scheduler.hpp.

#include "mesh_scheduler.hpp"

#include "dc/core/profile.hpp"
#include "dc/meshing/mesher.hpp"

#include <algorithm>
#include <limits>

namespace dc::client {
namespace {

i32 distance2(world::ChunkCoord c, std::span<const ivec3> playerVoxels) {
    i32 best = std::numeric_limits<i32>::max();
    for (ivec3 v : playerVoxels) {
        const ivec3 d = c.v - world::chunkOf(v).v;
        best = std::min(best, d.x * d.x + d.y * d.y + d.z * d.z);
    }
    return best;
}

} // namespace

MeshScheduler::MeshScheduler(world::World& world, render::Renderer& renderer, JobSystem* jobs)
    : m_world(world), m_renderer(renderer), m_jobs(jobs) {}

MeshScheduler::~MeshScheduler() {
    if (m_jobs)
        for (const JobHandle& h : m_handles)
            m_jobs->wait(h);
}

void MeshScheduler::chunkRemoved(world::ChunkCoord c) {
    m_queued.erase(c);
    m_urgent.erase(c);
    ++m_epoch[c]; // results still in flight for it are now stale
    if (m_resident.erase(c) > 0)
        m_renderer.remove(c);
}

void MeshScheduler::voxelEdited(ivec3 voxel) {
    const world::ChunkCoord c = world::chunkOf(voxel);
    m_urgent.insert(c);
    // A voxel on a chunk border also changes the neighbour's faces and AO.
    const ivec3 l = world::localOf(voxel);
    for (int axis = 0; axis < 3; ++axis) {
        ivec3 d(0);
        if (l[axis] == 0)
            d[axis] = -1;
        else if (l[axis] == world::kChunkMask)
            d[axis] = 1;
        else
            continue;
        m_urgent.insert(world::ChunkCoord(c.v + d));
    }
}

void MeshScheduler::apply(world::ChunkCoord c, const meshing::MeshData& mesh) {
    if (mesh.empty()) {
        if (m_resident.erase(c) > 0)
            m_renderer.remove(c);
        return;
    }
    m_renderer.upload(c, mesh);
    m_resident.insert(c);
    ++m_uploadedTotal;
}

void MeshScheduler::meshNow(world::ChunkCoord c) {
    ++m_epoch[c];
    m_queued.erase(c);
    const world::ChunkData* data = m_world.findChunk(c);
    if (!data || data->isEmpty()) {
        apply(c, {});
        return;
    }
    const meshing::MeshData mesh = meshing::meshChunk(m_world.gatherNeighborhood(c), m_world.registry());
    ++m_meshedTotal;
    apply(c, mesh);
}

void MeshScheduler::update(std::span<const ivec3> playerVoxels, u32 maxJobs, u32 maxUploads) {
    DC_PROFILE_ZONE();

    // 1. Everything the world changed since last frame.
    m_drained.clear();
    m_world.drainDirty(m_drained);
    for (const world::ChunkCoord& c : m_drained)
        if (m_world.hasChunk(c))
            m_queued.insert(c);

    // 2. Edited chunks: mesh now, on this thread, so the edit is on screen this frame.
    for (const world::ChunkCoord& c : m_urgent)
        if (m_world.hasChunk(c))
            meshNow(c);
    m_urgent.clear();

    // 3. Collect finished jobs.
    {
        std::lock_guard lock(m_doneMutex);
        for (Result& r : m_done) {
            m_inFlight.erase(r.coord);
            m_ready.push_back(std::move(r));
        }
        m_done.clear();
    }
    std::erase_if(m_handles, [&](const JobHandle& h) { return m_jobs && m_jobs->isDone(h); });

    // 4. Upload results within the budget. Stale ones (a newer mesh was scheduled, or
    //    the chunk left) are dropped without costing budget.
    u32 uploads = 0;
    usize keep = 0;
    for (usize i = 0; i < m_ready.size(); ++i) {
        Result& r = m_ready[i];
        auto e = m_epoch.find(r.coord);
        const bool current = e != m_epoch.end() && e->second == r.epoch && m_world.hasChunk(r.coord);
        if (!current)
            continue;
        if (uploads < maxUploads) {
            apply(r.coord, r.mesh);
            ++uploads;
        } else {
            m_ready[keep++] = std::move(r);
        }
    }
    m_ready.resize(keep);

    // 5. Schedule jobs for the nearest dirty chunks. Empty (all-air) chunks need no job.
    if (m_queued.empty())
        return;
    std::vector<std::pair<i32, world::ChunkCoord>> order;
    order.reserve(m_queued.size());
    for (const world::ChunkCoord& c : m_queued) {
        if (m_inFlight.contains(c))
            continue; // re-queued after the running job finishes
        const world::ChunkData* data = m_world.findChunk(c);
        if (!data)
            continue;
        if (data->isEmpty()) {
            order.emplace_back(-1, c); // free: handled below without a job
            continue;
        }
        order.emplace_back(distance2(c, playerVoxels), c);
    }
    const usize n = std::min<usize>(order.size(), maxJobs);
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(n), order.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
    u32 jobs = 0;
    for (const auto& [d2, c] : order) {
        if (d2 < 0) {
            meshNow(c); // empty: just drops any old mesh
            continue;
        }
        if (jobs >= maxJobs)
            break;
        ++jobs;
        m_queued.erase(c);
        const u32 epoch = ++m_epoch[c];
        if (!m_jobs) {
            meshNow(c);
            continue;
        }
        m_inFlight.insert(c);
        ++m_meshedTotal;
        // The neighbourhood is a copy, so the job never touches the world.
        m_handles.push_back(m_jobs->submit(
            [this, c, epoch, nb = m_world.gatherNeighborhood(c)] {
                meshing::MeshData mesh = meshing::meshChunk(nb, m_world.registry());
                std::lock_guard lock(m_doneMutex);
                m_done.push_back({c, epoch, std::move(mesh)});
            },
            JobPriority::Normal));
    }
}

MeshSchedulerStats MeshScheduler::stats() const {
    MeshSchedulerStats s;
    s.queued = static_cast<u32>(m_queued.size());
    s.inFlight = static_cast<u32>(m_inFlight.size());
    s.resident = static_cast<u32>(m_resident.size());
    s.meshedTotal = m_meshedTotal;
    s.uploadedTotal = m_uploadedTotal;
    return s;
}

} // namespace dc::client
