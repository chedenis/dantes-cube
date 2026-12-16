#pragma once
// Keeps the renderer's chunk meshes in step with the client's world copy (WS7).
//
// Each frame: chunks the world reports dirty are queued; chunks touched by a
// block edit are meshed right away on the calling thread so the edit shows the
// same frame; the rest are meshed on worker jobs, nearest to a player first,
// and finished meshes are uploaded within a per-frame budget.
//
// Meshes are lit (dc/world/light.hpp): each mesh computes its chunk's sky and
// block light from a copy of the blocks within 16 voxels. An edit changes light
// up to 15 voxels away, and below it when the edit opens or closes a sky
// column, so those chunks are re-lit and re-meshed too (on jobs; only the
// edited chunk and its border neighbours mesh immediately).
//
// Light is kept per chunk once worked out (the 34^3 neighbourhood the mesher
// reads), like Minecraft's stored light: a re-mesh whose cause cannot change
// light (water and lava flowing, a block swapped for one with the same
// opacity and glow) reuses it, skipping both the 64^3 light-region copy on
// this thread and the flood fill on the job. Anything that can change a
// chunk's light (an opacity or glow edit within reach, the sky column it opens
// or closes, a chunk arriving or leaving next to it) drops its stored light.
// At most kMaxStoredLight chunks keep theirs (nearest to a player win).
//
// Every scheduled mesh carries an epoch per chunk. A result is uploaded only if
// no newer mesh of that chunk was scheduled since, so a slow job can never
// overwrite the mesh of a later edit.

#include <atomic>
#include <memory>
#include <mutex>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "dc/core/jobs.hpp"
#include "dc/core/types.hpp"
#include "dc/meshing/mesh.hpp"
#include "dc/render/renderer.hpp"
#include "dc/world/light.hpp"
#include "dc/world/world.hpp"

namespace dc::client {

struct MeshSchedulerStats {
    u32 queued = 0;        // dirty chunks waiting for a job
    u32 inFlight = 0;      // jobs running
    u32 resident = 0;      // chunks with a mesh on the GPU
    u64 meshedTotal = 0;   // meshes built (jobs + immediate)
    u64 uploadedTotal = 0; // meshes handed to the renderer
    u64 litTotal = 0;      // meshes that had to work out light (the rest reused stored light)
    u32 storedLight = 0;   // chunks whose light is stored
};

class MeshScheduler : NonCopyable {
public:
    MeshScheduler(world::World& world, render::Renderer& renderer, JobSystem* jobs);
    ~MeshScheduler(); // waits for running jobs

    // Chunk the server unloaded: its mesh goes away now.
    void chunkRemoved(world::ChunkCoord c);
    // Voxel changed by an edit (call after the world has it): its chunk (and
    // neighbours sharing that border) mesh immediately; chunks whose light it
    // changes are queued.
    void voxelEdited(ivec3 voxel);
    // Voxel changed from `before` (call after the world has it). With
    // `immediate`, as voxelEdited; otherwise its chunk and border neighbours
    // are queued for jobs like any dirty chunk. That is for changes nobody on
    // this machine is waiting on (flowing water and lava, other players), which
    // can touch dozens of chunks every tick: meshing those on this thread
    // stalled a frame at every server tick. Light is only re-done around the
    // voxel when its opacity or glow changed.
    void voxelChanged(ivec3 voxel, world::BlockId before, bool immediate);

    // Light gathers copy 27 chunks (~0.4 ms), on the calling thread, so jobs
    // started per frame are capped at this many regardless of maxJobs, and
    // stop once kGatherBudgetSeconds of this frame went to gathering, except
    // for chunks within two of a player (squared chunk distance kNearChunks2).
    static constexpr u32 kMaxLitJobsPerFrame = 8;
    static constexpr f64 kGatherBudgetSeconds = 0.002;
    static constexpr i32 kNearChunks2 = 12;
    // Stored neighbourhood light is ~39 KB a chunk: this caps it near 20 MB.
    static constexpr usize kMaxStoredLight = 512;

    // Drains the world's dirty queue, meshes edited chunks, schedules jobs and uploads results.
    void update(std::span<const ivec3> playerVoxels, u32 maxJobs, u32 maxUploads);

    MeshSchedulerStats stats() const;

private:
    using Light = std::shared_ptr<const std::vector<u8>>;
    struct Result {
        world::ChunkCoord coord;
        u32 epoch = 0;
        meshing::MeshData mesh;
        Light newLight;    // set when the job worked light out: store it if still current
        u32 lightGen = 0;
    };

    // Mesh from a neighbourhood copy: with `stored` light, or working it out from `region`.
    static meshing::MeshData buildMesh(world::ChunkNeighborhood& nb, const Light& stored,
                                       const world::LightRegion* region, const world::BlockRegistry& registry,
                                       Light* worked);
    void dropLight(world::ChunkCoord c);            // its stored light may be wrong now
    void dropLightAround(world::ChunkCoord c);      // c and the 26 chunks around it
    Light storedLight(world::ChunkCoord c) const;   // null when it must be worked out
    void keepLight(world::ChunkCoord c, u32 gen, Light light);
    void trimStoredLight(std::span<const ivec3> playerVoxels);

    void meshNow(world::ChunkCoord c);
    void queueLightAffected(ivec3 lo, ivec3 hi); // loaded chunks within 15 voxels of the box (drops their light)
    void queueSkyAndLight(ivec3 voxel);          // the column the voxel opens or closes, plus light reach
    // The voxel's chunk and the neighbours sharing its border, into `into`.
    static void addFaceChunks(ivec3 voxel, std::unordered_set<world::ChunkCoord, world::ChunkCoordHash>& into);
    void apply(world::ChunkCoord c, const meshing::MeshData& mesh);

    world::World& m_world; // the client's copy; this class drains its dirty queue
    render::Renderer& m_renderer;
    JobSystem* m_jobs;

    std::vector<world::ChunkCoord> m_drained;                                  // scratch
    std::vector<world::ChunkCoord> m_gone;                                     // scratch
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> m_queued;     // dirty, not yet scheduled
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> m_urgent;     // mesh this frame
    std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> m_epoch; // latest scheduled mesh
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> m_inFlight;
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> m_resident;
    std::vector<JobHandle> m_handles;
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> m_known;            // loaded chunks seen
    std::unordered_map<world::ChunkCoord, Light, world::ChunkCoordHash> m_light;      // stored light
    std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> m_lightGen;    // bumped by dropLight

    mutable std::mutex m_doneMutex;
    std::vector<Result> m_done; // filled by jobs
    std::vector<Result> m_ready; // results waiting for an upload slot (main thread only)

    u64 m_meshedTotal = 0;
    u64 m_uploadedTotal = 0;
    std::atomic<u64> m_litTotal{0};
};

} // namespace dc::client
