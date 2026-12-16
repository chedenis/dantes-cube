// MeshScheduler lighting (WS7): an edit re-meshes every chunk its light
// reaches (15 voxels, plus the sky column below it), not only the chunks whose
// blocks it touches. The greedy mesher bakes nb.light into vertices.

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <unordered_map>

#include "dc/core/jobs.hpp"
#include "dc/render/renderer.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/light.hpp"
#include "dc/world/world.hpp"
#include "mesh_scheduler.hpp"

using namespace dc;

namespace {

class MeshKeeper final : public render::Renderer {
public:
    bool loadBlockTextures(std::span<const std::string>, const std::filesystem::path&) override { return true; }
    void upload(world::ChunkCoord c, const meshing::MeshData& mesh) override {
        meshes[c] = mesh;
        ++uploads[c];
    }
    void remove(world::ChunkCoord c) override { meshes.erase(c); }
    void setEntityBoxes(std::span<const render::EntityBox>) override {}
    render::ModelId addModel(const render::ModelMesh&) override { return 1; }
    void setModelInstances(std::span<const render::ModelInstance>) override {}
    void setClimateTint(const render::ClimateTint&) override {}
    void render(std::span<const render::View>) override {}
    void resize(u32, u32) override {}
    render::RenderStats stats() const override { return {}; }
    bool isNull() const override { return false; }

    std::unordered_map<world::ChunkCoord, meshing::MeshData, world::ChunkCoordHash> meshes;
    std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> uploads;
};

world::BlockDesc glowDesc() {
    world::BlockDesc d;
    d.name = "test_glow";
    d.lightEmission = 15;
    return d;
}

world::BlockDesc glassDesc() {
    world::BlockDesc d;
    d.name = "test_glass"; // clear: light passes, like water for light
    d.opaque = false;
    return d;
}

world::BlockDesc brickDesc() {
    world::BlockDesc d;
    d.name = "test_brick"; // opaque, no glow: like stone for light
    return d;
}

struct Scene {
    world::BlockRegistry registry;
    world::CoreBlocks core = world::registerCoreBlocks(registry);
    world::BlockId glow = registry.add(glowDesc());
    world::BlockId brick = registry.add(brickDesc());
    world::BlockId glass = registry.add(glassDesc());
    world::World world{registry};
    MeshKeeper renderer;
    JobSystem jobs;
    client::MeshScheduler mesher{world, renderer, &jobs};

    // Chunks x and z in [-1, 1], y in [minY, 1]: stone in chunk row y = -1
    // (top face at y = 0) or, with a deep floor, only a stone layer at y = -90.
    explicit Scene(bool deepFloor = false) {
        const i32 minY = deepFloor ? -3 : -1;
        for (i32 y = minY; y <= 1; ++y)
            for (i32 z = -1; z <= 1; ++z)
                for (i32 x = -1; x <= 1; ++x) {
                    world::ChunkData d;
                    if (!deepFloor && y == -1)
                        d.fill(core.stone);
                    if (deepFloor && y == -3)
                        for (i32 lz = 0; lz < world::kChunkSize; ++lz)
                            for (i32 lx = 0; lx < world::kChunkSize; ++lx)
                                d.set(ivec3(lx, 6, lz), core.stone); // y = -96 + 6 = -90
                    world.insertChunk(world::ChunkCoord(ivec3(x, y, z)), std::move(d));
                }
        settle();
        renderer.uploads.clear();
    }

    void settle() {
        const ivec3 player(0, 1, 0);
        for (int i = 0; i < 20000; ++i) {
            mesher.update({&player, 1}, 32, 1000);
            const client::MeshSchedulerStats s = mesher.stats();
            if (s.queued == 0 && s.inFlight == 0)
                return;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        FAIL() << "mesher never settled: queued " << mesher.stats().queued << " in flight " << mesher.stats().inFlight;
    }

    void edit(ivec3 voxel, world::BlockId id) {
        ASSERT_TRUE(world.setBlock(voxel, id));
        mesher.voxelEdited(voxel);
    }

    // A change from the server (flowing water, someone else's edit).
    void change(ivec3 voxel, world::BlockId id, bool immediate) {
        const world::BlockId before = world.getBlock(voxel);
        ASSERT_TRUE(world.setBlock(voxel, id));
        mesher.voxelChanged(voxel, before, immediate);
    }

    void updateOnce() {
        const ivec3 player(0, 1, 0);
        mesher.update({&player, 1}, 32, 1000);
    }
};

// The chunk's mesh with light worked out from scratch, for comparing with the scheduler's.
meshing::MeshData freshMesh(const world::World& w, world::ChunkCoord c) {
    world::ChunkNeighborhood nb = w.gatherNeighborhood(c);
    world::computeNeighborhoodLight(world::gatherLightRegion(w, c), w.registry(), nb.light);
    return meshing::meshChunk(nb, w.registry());
}

const world::ChunkCoord kFloor(ivec3(0, -1, 0));
const world::ChunkCoord kEastFloor(ivec3(1, -1, 0));

} // namespace

TEST(MeshSchedulerLight, EditRemeshesChunksItsLightReaches) {
    Scene s;
    // Two voxels from chunk x = 1 and not on any chunk border: the block change
    // itself dirties only chunk (0, 0, 0), but its light reaches the floor
    // chunks below it and east of it.
    s.edit({29, 0, 16}, s.glow);
    s.settle();
    EXPECT_GE(s.renderer.uploads[kFloor], 1u);
    EXPECT_GE(s.renderer.uploads[kEastFloor], 1u);
    // Beyond 15 voxels: untouched.
    EXPECT_EQ(s.renderer.uploads[world::ChunkCoord(ivec3(-1, -1, -1))], 0u);
}

TEST(MeshSchedulerLight, EditUnderOpenSkyRemeshesTheColumnBelow) {
    Scene s(/*deepFloor=*/true);
    const world::ChunkCoord deep(ivec3(0, -3, 0));
    ASSERT_TRUE(s.renderer.meshes.contains(deep));
    // A block at y = 20 shades the floor 110 voxels below: far beyond light's
    // reach, but nothing else lies above that floor.
    s.edit({16, 20, 16}, s.core.stone);
    s.settle();
    EXPECT_GE(s.renderer.uploads[deep], 1u);
    EXPECT_EQ(s.renderer.uploads[world::ChunkCoord(ivec3(-1, -3, -1))], 0u) << "out of reach of the column";
}

TEST(MeshSchedulerLight, EditUnderARoofLeavesTheColumnBelowAlone) {
    Scene s(/*deepFloor=*/true);
    const world::ChunkCoord deep(ivec3(0, -3, 0));
    s.edit({16, 30, 16}, s.core.stone); // the roof
    s.settle();
    s.renderer.uploads.clear();
    s.edit({16, 20, 16}, s.core.stone); // under the roof: sky light below is unchanged
    s.settle();
    EXPECT_EQ(s.renderer.uploads[deep], 0u);
}

// Server-driven changes (fluids can touch dozens of chunks a tick) must not be
// meshed on the frame's thread: they wait for a job, our own edits do not.
TEST(MeshSchedulerChanges, BackgroundChangeMeshesOnAJobNotThisFrame) {
    Scene s;
    const world::ChunkCoord c(ivec3(0, 0, 0));
    s.change({8, 4, 8}, s.core.stone, /*immediate=*/false);
    s.updateOnce();
    EXPECT_EQ(s.renderer.uploads[c], 0u) << "meshed on the calling thread";
    s.settle();
    EXPECT_GE(s.renderer.uploads[c], 1u);
}

TEST(MeshSchedulerChanges, OwnChangeMeshesThisFrame) {
    Scene s;
    const world::ChunkCoord c(ivec3(0, 0, 0));
    s.change({8, 4, 8}, s.core.stone, /*immediate=*/true);
    s.updateOnce();
    EXPECT_EQ(s.renderer.uploads[c], 1u);
}

TEST(MeshSchedulerChanges, UnchangedVoxelMeshesNothing) {
    Scene s;
    // A confirmed prediction: the world already has the block.
    s.mesher.voxelChanged({8, 4, 8}, s.world.getBlock({8, 4, 8}), true);
    s.settle();
    EXPECT_TRUE(s.renderer.uploads.empty());
}

TEST(MeshSchedulerChanges, ChangeThatKeepsLightOnlyRemeshesItsChunk) {
    Scene s;
    s.edit({29, 4, 16}, s.core.stone);
    s.settle();
    s.renderer.uploads.clear();
    // Stone to another opaque, dark block: the floor's light is unchanged.
    s.change({29, 4, 16}, s.brick, false);
    s.settle();
    EXPECT_GE(s.renderer.uploads[world::ChunkCoord(ivec3(0, 0, 0))], 1u);
    EXPECT_EQ(s.renderer.uploads[kFloor], 0u);
    EXPECT_EQ(s.renderer.uploads[kEastFloor], 0u);
}

TEST(MeshSchedulerChanges, GlowChangeRelightsItsReach) {
    Scene s;
    s.edit({29, 4, 16}, s.brick);
    s.settle();
    s.renderer.uploads.clear();
    s.change({29, 4, 16}, s.glow, false); // same opacity, now glowing

    s.settle();
    EXPECT_GE(s.renderer.uploads[kFloor], 1u);
    EXPECT_GE(s.renderer.uploads[kEastFloor], 1u);
}

// ---- Stored light ------------------------------------------------------------

TEST(MeshSchedulerStoredLight, ChangeThatKeepsLightReusesStoredLight) {
    Scene s;
    s.edit({20, 4, 16}, s.glow); // some block light to get right
    s.settle();
    const u64 lit = s.mesher.stats().litTotal;
    const u64 meshed = s.mesher.stats().meshedTotal;
    EXPECT_GT(s.mesher.stats().storedLight, 0u);
    // Clear blocks come and go next to the lamp, like flowing water.
    for (int i = 0; i < 4; ++i) {
        s.change({21 + i, 4, 16}, s.glass, false);
        s.settle();
    }
    EXPECT_GE(s.mesher.stats().meshedTotal, meshed + 4);
    EXPECT_EQ(s.mesher.stats().litTotal, lit); // no light worked out again
    const world::ChunkCoord c(ivec3(0, 0, 0));
    EXPECT_EQ(s.renderer.meshes[c].vertices, freshMesh(s.world, c).vertices);
}

TEST(MeshSchedulerStoredLight, OpacityChangeWorksLightOutAgain) {
    Scene s;
    s.settle();
    const u64 lit = s.mesher.stats().litTotal;
    s.change({20, 4, 16}, s.brick, false); // opaque: shades the floor below
    s.settle();
    EXPECT_GT(s.mesher.stats().litTotal, lit);
    EXPECT_EQ(s.renderer.meshes[kFloor].vertices, freshMesh(s.world, kFloor).vertices);
    // Then a clear block beside it: reuses the new light, and it is still right.
    const u64 lit2 = s.mesher.stats().litTotal;
    s.change({21, 0, 16}, s.glass, false);
    s.settle();
    EXPECT_EQ(s.mesher.stats().litTotal, lit2);
    EXPECT_EQ(s.renderer.meshes[kFloor].vertices, freshMesh(s.world, kFloor).vertices);
    const world::ChunkCoord c(ivec3(0, 0, 0));
    EXPECT_EQ(s.renderer.meshes[c].vertices, freshMesh(s.world, c).vertices);
}

TEST(MeshSchedulerStoredLight, ArrivingChunkDropsTheLightAroundIt) {
    Scene s;
    // A lamp in a chunk that arrives later lights the floor beside it.
    world::ChunkData lamp;
    lamp.set(ivec3(1, 2, 16), s.glow); // voxel (65, 2, 16): 2 chunks east of the centre column
    s.edit({63, 1, 16}, s.glass);      // something to re-mesh at the east edge later
    s.settle();
    s.world.insertChunk(world::ChunkCoord(ivec3(2, 0, 0)), std::move(lamp));
    s.settle();
    // A light-neutral change in the east floor chunk must not bring back old light.
    s.change({62, -1, 16}, s.brick, false);
    s.settle();
    EXPECT_EQ(s.renderer.meshes[kEastFloor].vertices, freshMesh(s.world, kEastFloor).vertices);
    const world::ChunkCoord east(ivec3(1, 0, 0));
    EXPECT_EQ(s.renderer.meshes[east].vertices, freshMesh(s.world, east).vertices);
}

TEST(MeshSchedulerStoredLight, RemovedChunkDropsTheLightAroundIt) {
    Scene s;
    // A roof: its chunk holds the shade on the floor below.
    for (i32 z = 4; z < 28; ++z)
        for (i32 x = 4; x < 28; ++x)
            s.edit({x, 4, z}, s.brick);
    s.settle();
    const auto shaded = s.renderer.meshes[kFloor].vertices;
    ASSERT_EQ(shaded, freshMesh(s.world, kFloor).vertices);
    s.world.removeChunk(world::ChunkCoord(ivec3(0, 0, 0)));
    s.mesher.chunkRemoved(world::ChunkCoord(ivec3(0, 0, 0)));
    s.settle();
    s.change({21, -1, 16}, s.brick, false); // light-neutral: stone to brick
    s.settle();
    const auto open = freshMesh(s.world, kFloor).vertices; // the roof went with its chunk
    EXPECT_NE(open, shaded);
    EXPECT_EQ(s.renderer.meshes[kFloor].vertices, open);
}
