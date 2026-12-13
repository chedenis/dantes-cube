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

struct Scene {
    world::BlockRegistry registry;
    world::CoreBlocks core = world::registerCoreBlocks(registry);
    world::BlockId glow = registry.add(glowDesc());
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
        FAIL() << "mesher never settled";
    }

    void edit(ivec3 voxel, world::BlockId id) {
        ASSERT_TRUE(world.setBlock(voxel, id));
        mesher.voxelEdited(voxel);
    }
};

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
