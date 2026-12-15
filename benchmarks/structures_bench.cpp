// Structures (dungeons, mineshafts, ruins, catacombs). apply() runs for every
// generated chunk, so the common case (nothing there) must be cheap, and a
// chunk through a dungeon or mineshaft should cost a fraction of generate().

#include <benchmark/benchmark.h>

#include <memory>

#include "blocks.hpp"
#include "dc/worldgen/generator.hpp"
#include "structures.hpp"
#include "towns.hpp"

using namespace dc;

namespace {

struct Fixture {
    world::BlockRegistry registry;
    game::GameBlocks blocks = game::registerGameBlocks(registry);
    std::shared_ptr<game::TownPass> towns = std::make_shared<game::TownPass>(registry);
    std::shared_ptr<game::StructurePass> structures = std::make_shared<game::StructurePass>(registry, towns);
    worldgen::Generator gen{registry, worldgen::Seed{0xC0FFEEull}};
    world::ChunkCoord dungeon{}, mineshaft{};
    Fixture() {
        for (const game::StructureInfo& s :
             structures->structuresIn(gen, ivec3(-1200, -500, -1200), ivec3(1200, 100, 1200))) {
            if (s.kind == game::StructureKind::Dungeon && dungeon.v == ivec3(0))
                dungeon = world::chunkOf(s.origin);
            if (s.kind == game::StructureKind::Mineshaft && mineshaft.v == ivec3(0))
                mineshaft = world::chunkOf(s.origin);
        }
    }
};

Fixture& fixture() {
    static Fixture f;
    return f;
}

void stamp(benchmark::State& state, world::ChunkCoord c) {
    Fixture& f = fixture();
    world::ChunkData chunk = f.gen.generate(c);
    for (auto _ : state) {
        f.structures->apply(f.gen, c, chunk);
        benchmark::DoNotOptimize(chunk);
    }
    state.SetItemsProcessed(state.iterations());
}

} // namespace

// A surface chunk far from towns: ruins are planned (terrain samples), usually nothing.
static void BM_StructuresApplySurface(benchmark::State& state) { stamp(state, world::ChunkCoord{ivec3(20, 0, 20)}); }
BENCHMARK(BM_StructuresApplySurface);

// A chunk holding a dungeon room.
static void BM_StructuresApplyDungeon(benchmark::State& state) { stamp(state, fixture().dungeon); }
BENCHMARK(BM_StructuresApplyDungeon);

// The chunk with a mineshaft hub (corridors planned from scratch every call).
static void BM_StructuresApplyMineshaft(benchmark::State& state) { stamp(state, fixture().mineshaft); }
BENCHMARK(BM_StructuresApplyMineshaft);
