// Chunk mesh scheduling for the client (WS7). See mesh_scheduler.hpp.

#include "mesh_scheduler.hpp"

#include "dc/core/profile.hpp"
#include "dc/core/time.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/light.hpp"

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

// Light reaches 15 voxels (Manhattan steps) from a change.
constexpr i32 kLightReach = world::kMaxLight;
// How far an edit looks up for a roof, and down for the next one, in voxels.
constexpr i32 kSkyScanVoxels = 16 * world::kChunkSize;

} // namespace

meshing::MeshData MeshScheduler::buildMesh(world::ChunkNeighborhood& nb, const Light& stored,
                                           const world::LightRegion* region, const world::BlockRegistry& registry,
                                           Light* worked) {
    if (stored) {
        nb.light = *stored;
        return meshing::meshChunk(nb, registry);
    }
    world::computeNeighborhoodLight(*region, registry, nb.light);
    meshing::MeshData mesh = meshing::meshChunk(nb, registry);
    if (worked)
        *worked = std::make_shared<const std::vector<u8>>(std::move(nb.light));
    return mesh;
}

void MeshScheduler::dropLight(world::ChunkCoord c) {
    m_light.erase(c);
    ++m_lightGen[c];
}

void MeshScheduler::dropLightAround(world::ChunkCoord c) {
    for (i32 dy = -1; dy <= 1; ++dy)
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx)
                dropLight(world::ChunkCoord(c.v + ivec3(dx, dy, dz)));
}

MeshScheduler::Light MeshScheduler::storedLight(world::ChunkCoord c) const {
    auto it = m_light.find(c);
    return it == m_light.end() ? nullptr : it->second;
}

void MeshScheduler::keepLight(world::ChunkCoord c, u32 gen, Light light) {
    auto g = m_lightGen.find(c);
    const u32 current = g == m_lightGen.end() ? 0u : g->second;
    if (gen == current && m_world.hasChunk(c))
        m_light[c] = std::move(light);
}

void MeshScheduler::trimStoredLight(std::span<const ivec3> playerVoxels) {
    if (m_light.size() <= kMaxStoredLight)
        return;
    std::vector<std::pair<i32, world::ChunkCoord>> order;
    order.reserve(m_light.size());
    for (const auto& [c, light] : m_light)
        order.emplace_back(distance2(c, playerVoxels), c);
    const auto keep = static_cast<std::ptrdiff_t>(kMaxStoredLight);
    std::nth_element(order.begin(), order.begin() + keep, order.end(),
                     [](const auto& a, const auto& b) { return a.first < b.first; });
    for (auto it = order.begin() + keep; it != order.end(); ++it)
        m_light.erase(it->second); // no gen bump: the light was right, just not kept
}

MeshScheduler::MeshScheduler(world::World& world, render::Renderer& renderer, JobSystem* jobs)
    : m_world(world), m_renderer(renderer), m_jobs(jobs) {}

MeshScheduler::~MeshScheduler() {
    if (m_jobs)
        for (const JobHandle& h : m_handles)
            m_jobs->wait(h);
    // Leaving a world (back to the title screen): its chunks go with it.
    for (const world::ChunkCoord& c : m_resident)
        m_renderer.remove(c);
}

void MeshScheduler::chunkRemoved(world::ChunkCoord c) {
    m_known.erase(c);
    dropLightAround(c); // its neighbours lose the light it held or blocked
    m_queued.erase(c);
    m_urgent.erase(c);
    ++m_epoch[c]; // results still in flight for it are now stale
    if (m_resident.erase(c) > 0)
        m_renderer.remove(c);
}

void MeshScheduler::addFaceChunks(ivec3 voxel, std::unordered_set<world::ChunkCoord, world::ChunkCoordHash>& into) {
    const world::ChunkCoord c = world::chunkOf(voxel);
    into.insert(c);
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
        into.insert(world::ChunkCoord(c.v + d));
    }
}

void MeshScheduler::voxelEdited(ivec3 voxel) {
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> faces;
    addFaceChunks(voxel, faces);
    for (const world::ChunkCoord& c : faces) {
        m_urgent.insert(c);
        dropLight(c);
    }
    queueSkyAndLight(voxel);
}

void MeshScheduler::voxelChanged(ivec3 voxel, world::BlockId before, bool immediate) {
    const world::BlockRegistry& reg = m_world.registry();
    const world::BlockId after = m_world.getBlock(voxel);
    if (after == before)
        return;
    // Light depends only on opacity and glow (light.cpp). When neither changed
    // (water and lava flowing) the chunks keep their stored light.
    const bool opacity = reg.isOpaque(before) != reg.isOpaque(after);
    const bool glow = reg.info(before).lightEmission != reg.info(after).lightEmission;
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> faces;
    addFaceChunks(voxel, faces);
    for (const world::ChunkCoord& c : faces) {
        (immediate ? m_urgent : m_queued).insert(c);
        if (opacity || glow)
            dropLight(c);
    }
    if (opacity)
        queueSkyAndLight(voxel);
    else if (glow)
        queueLightAffected(voxel, voxel);
}

// Light: everything within reach of the voxel. If nothing opaque lies above
// it, the edit also opens or closes sky light for the column below, down to
// the next opaque block.
void MeshScheduler::queueSkyAndLight(ivec3 voxel) {
    ivec3 lo = voxel;
    const world::BlockRegistry& reg = m_world.registry();
    bool skyOpen = true;
    for (i32 dy = 1; dy <= kSkyScanVoxels; ++dy) {
        const ivec3 v = voxel + ivec3(0, dy, 0);
        if (!m_world.hasChunk(world::chunkOf(v)))
            break; // unloaded reads as air: open sky, as in gatherLightRegion
        if (reg.isOpaque(m_world.getBlock(v))) {
            skyOpen = false;
            break;
        }
    }
    if (skyOpen) {
        for (i32 dy = 1; dy <= kSkyScanVoxels; ++dy) {
            const ivec3 v = voxel - ivec3(0, dy, 0);
            if (!m_world.hasChunk(world::chunkOf(v)) || reg.isOpaque(m_world.getBlock(v)))
                break;
            lo = v;
        }
    }
    queueLightAffected(lo, voxel);
}

void MeshScheduler::queueLightAffected(ivec3 lo, ivec3 hi) {
    const ivec3 c0 = world::chunkOf(lo - ivec3(kLightReach)).v;
    const ivec3 c1 = world::chunkOf(hi + ivec3(kLightReach)).v;
    for (i32 y = c0.y; y <= c1.y; ++y)
        for (i32 z = c0.z; z <= c1.z; ++z)
            for (i32 x = c0.x; x <= c1.x; ++x) {
                const world::ChunkCoord c(ivec3(x, y, z));
                if (!m_world.hasChunk(c))
                    continue;
                // Manhattan distance between the box and the chunk's voxels.
                const ivec3 cLo = c.v * world::kChunkSize;
                const ivec3 cHi = cLo + ivec3(world::kChunkSize - 1);
                i32 d = 0;
                for (int a = 0; a < 3; ++a)
                    d += std::max({0, cLo[a] - hi[a], lo[a] - cHi[a]});
                if (d > kLightReach)
                    continue;
                dropLight(c);
                if (!m_urgent.contains(c))
                    m_queued.insert(c);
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
    world::ChunkNeighborhood nb = m_world.gatherNeighborhood(c);
    const Light stored = storedLight(c);
    meshing::MeshData mesh;
    if (stored) {
        mesh = buildMesh(nb, stored, nullptr, m_world.registry(), nullptr);
    } else {
        const world::LightRegion region = world::gatherLightRegion(m_world, c);
        Light worked;
        mesh = buildMesh(nb, nullptr, &region, m_world.registry(), &worked);
        ++m_litTotal;
        keepLight(c, m_lightGen[c], std::move(worked));
    }
    ++m_meshedTotal;
    apply(c, mesh);
}

void MeshScheduler::update(std::span<const ivec3> playerVoxels, u32 maxJobs, u32 maxUploads) {
    DC_PROFILE_ZONE();

    // 1. Everything the world changed since last frame.
    m_drained.clear();
    m_world.drainDirty(m_drained);
    for (const world::ChunkCoord& c : m_drained) {
        if (!m_world.hasChunk(c))
            continue;
        if (m_known.insert(c).second)
            dropLightAround(c); // arrived: light around it changes
        m_queued.insert(c);
    }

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
            if (r.newLight)
                keepLight(r.coord, r.lightGen, std::move(r.newLight));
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

    trimStoredLight(playerVoxels);

    // 5. Schedule jobs for the nearest dirty chunks. Empty (all-air) chunks need no job.
    if (m_queued.empty())
        return;
    std::vector<std::pair<i32, world::ChunkCoord>> order;
    order.reserve(m_queued.size());
    m_gone.clear();
    for (const world::ChunkCoord& c : m_queued) {
        if (m_inFlight.contains(c))
            continue; // re-queued after the running job finishes
        const world::ChunkData* data = m_world.findChunk(c);
        if (!data) {
            m_gone.push_back(c); // a border neighbour that is not loaded: nothing to mesh
            continue;
        }
        if (data->isEmpty()) {
            order.emplace_back(-1, c); // free: handled below without a job
            continue;
        }
        order.emplace_back(distance2(c, playerVoxels), c);
    }
    for (const world::ChunkCoord& c : m_gone)
        m_queued.erase(c);
    maxJobs = std::min(maxJobs, kMaxLitJobsPerFrame);
    const usize n = std::min<usize>(order.size(), maxJobs);
    std::partial_sort(order.begin(), order.begin() + static_cast<std::ptrdiff_t>(n), order.end(),
                      [](const auto& a, const auto& b) { return a.first < b.first; });
    u32 jobs = 0;
    const Stopwatch gatherTime;
    for (const auto& [d2, c] : order) {
        if (d2 < 0) {
            meshNow(c); // empty: just drops any old mesh
            continue;
        }
        if (jobs >= maxJobs)
            break;
        // Chunks around a player always go; farther ones (lava pouring through
        // a cave below) wait for a frame with gather time to spare.
        if (jobs > 0 && d2 > kNearChunks2 && gatherTime.elapsedSeconds() >= kGatherBudgetSeconds)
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
        // The neighbourhood and light region are copies, so the job never touches
        // the world. With stored light there is no light region to copy at all.
        if (Light stored = storedLight(c)) {
            m_handles.push_back(m_jobs->submit(
                [this, c, epoch, stored = std::move(stored), nb = m_world.gatherNeighborhood(c)]() mutable {
                    meshing::MeshData mesh = buildMesh(nb, stored, nullptr, m_world.registry(), nullptr);
                    std::lock_guard lock(m_doneMutex);
                    m_done.push_back({c, epoch, std::move(mesh), nullptr, 0});
                },
                JobPriority::Normal));
            continue;
        }
        const u32 gen = m_lightGen[c];
        m_handles.push_back(m_jobs->submit(
            [this, c, epoch, gen, nb = m_world.gatherNeighborhood(c), region = world::gatherLightRegion(m_world, c)]() mutable {
                Light worked;
                meshing::MeshData mesh = buildMesh(nb, nullptr, &region, m_world.registry(), &worked);
                ++m_litTotal;
                std::lock_guard lock(m_doneMutex);
                m_done.push_back({c, epoch, std::move(mesh), std::move(worked), gen});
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
    s.litTotal = m_litTotal.load();
    s.storedLight = static_cast<u32>(m_light.size());
    return s;
}

} // namespace dc::client
