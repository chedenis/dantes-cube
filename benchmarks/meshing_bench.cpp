#include "dc/meshing/mesher.hpp"
#include "dc/world/world.hpp"
#include "support/meshing_fixtures.hpp"
#include "support/shape_fixtures.hpp"

#include <algorithm>
#include <benchmark/benchmark.h>

using namespace dc;

// Budget (docs/performance-budgets.md): < 100 us per typical surface chunk, single thread.
// CI enforces it with dc_meshing_budget (benchmarks/meshing_budget.cpp) on release builds.

namespace {

struct Blocks {
    world::BlockRegistry reg;
    world::CoreBlocks b = world::registerCoreBlocks(reg);
};

const Blocks& blocks() {
    static const Blocks k;
    return k;
}

void runMesher(benchmark::State& state, const world::ChunkNeighborhood& n, meshing::MeshOptions opt = {}) {
    u64 quads = 0;
    for (auto _ : state) {
        auto m = meshing::meshChunk(n, blocks().reg, opt);
        quads = m.quadCount();
        benchmark::DoNotOptimize(m);
    }
    state.counters["quads"] = static_cast<double>(quads);
}

} // namespace

// Flat layered surface (WS0 fixture): grass on top of stone.
static void BM_MeshSurfaceChunk(benchmark::State& state) {
    const auto& b = blocks().b;
    world::ChunkNeighborhood n;
    for (i32 y = -1; y < 16; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x)
                n.set(x, y, z, y == 15 ? b.grass : b.stone);
    runMesher(state, n);
}
BENCHMARK(BM_MeshSurfaceChunk);

// Rolling hills with grass, dirt, sand, ore speckles and caves.
static void BM_MeshTerrainSurface(benchmark::State& state) {
    runMesher(state, fixtures::terrainNeighborhood(blocks().b, world::ChunkCoord(0, 0, 0)));
}
BENCHMARK(BM_MeshTerrainSurface);

static void BM_MeshTerrainSurfaceNoAo(benchmark::State& state) {
    runMesher(state, fixtures::terrainNeighborhood(blocks().b, world::ChunkCoord(0, 0, 0)), {true, false});
}
BENCHMARK(BM_MeshTerrainSurfaceNoAo);

static void BM_MeshTerrainSurfaceNaive(benchmark::State& state) {
    runMesher(state, fixtures::terrainNeighborhood(blocks().b, world::ChunkCoord(0, 0, 0)), {false, true});
}
BENCHMARK(BM_MeshTerrainSurfaceNaive);

// Same chunk with a light field (sky falling off with depth, block light spots):
// smooth light averaging adds per-face work and can block some merges.
static void BM_MeshTerrainSurfaceLit(benchmark::State& state) {
    auto n = fixtures::terrainNeighborhood(blocks().b, world::ChunkCoord(0, 0, 0));
    n.light.resize(world::ChunkNeighborhood::kVolume);
    for (i32 y = -1; y <= world::kChunkSize; ++y)
        for (i32 z = -1; z <= world::kChunkSize; ++z)
            for (i32 x = -1; x <= world::kChunkSize; ++x)
                n.light[world::ChunkNeighborhood::index(x, y, z)] =
                    static_cast<u8>((std::clamp(y - 4, 0, 15) << 4) | ((x * 7 + z) % 11 == 0 ? 12 : 0));
    runMesher(state, n);
}
BENCHMARK(BM_MeshTerrainSurfaceLit);

// Underground: stone with caves and ore.
static void BM_MeshTerrainCaves(benchmark::State& state) {
    runMesher(state, fixtures::terrainNeighborhood(blocks().b, world::ChunkCoord(0, -2, 0)));
}
BENCHMARK(BM_MeshTerrainCaves);

// Sky and fully buried chunks hit the early-outs.
static void BM_MeshEmptyChunk(benchmark::State& state) {
    world::ChunkNeighborhood n;
    runMesher(state, n);
}
BENCHMARK(BM_MeshEmptyChunk);

static void BM_MeshBuriedChunk(benchmark::State& state) {
    world::ChunkNeighborhood n;
    std::fill(n.blocks.begin(), n.blocks.end(), blocks().b.stone);
    runMesher(state, n);
}
BENCHMARK(BM_MeshBuriedChunk);

// Random voxels at a given density (percent): worst cases for culling and merging.
static void BM_MeshRandom(benchmark::State& state) {
    const auto& b = blocks().b;
    const world::BlockId ids[] = {world::kAir, b.stone, b.dirt, b.grass, b.sand};
    runMesher(state, fixtures::randomNeighborhood(42, static_cast<f32>(state.range(0)) / 100.0f, ids, 5));
}
BENCHMARK(BM_MeshRandom)->Arg(10)->Arg(50)->Arg(90);

// Same typical terrain, but the registry also has shaped ids (as in the game).
static void BM_MeshTerrainSurfaceShapeIds(benchmark::State& state) {
    static const struct V {
        world::BlockRegistry reg;
        world::CoreBlocks b = world::registerCoreBlocks(reg);
        fixtures::ShapeIds s = fixtures::addShapeFamilies(reg);
    } v;
    const auto n = fixtures::terrainNeighborhood(v.b, world::ChunkCoord(0, 0, 0));
    for (auto _ : state) {
        auto m = meshing::meshChunk(n, v.reg);
        benchmark::DoNotOptimize(m);
    }
}
BENCHMARK(BM_MeshTerrainSurfaceShapeIds);

// Typical terrain with stairs, slabs, fences, ladders and plants on about one
// surface column in five (registry includes shaped ids, like the game's).
static void BM_MeshVillage(benchmark::State& state) {
    static const struct V {
        world::BlockRegistry reg;
        world::CoreBlocks b = world::registerCoreBlocks(reg);
        fixtures::ShapeIds s = fixtures::addShapeFamilies(reg);
    } v;
    const auto n = fixtures::villageNeighborhood(v.reg, v.b, v.s, world::ChunkCoord(0, 0, 0));
    u64 quads = 0;
    for (auto _ : state) {
        auto m = meshing::meshChunk(n, v.reg);
        quads = m.quadCount();
        benchmark::DoNotOptimize(m);
    }
    state.counters["quads"] = static_cast<double>(quads);
}
BENCHMARK(BM_MeshVillage);
