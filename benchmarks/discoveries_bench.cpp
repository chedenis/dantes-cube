// Discoverable areas (docs/discoveries.md). apply() runs for every generated
// chunk: the common case (no area there) must be cheap, and a chunk through an
// area should cost a fraction of generate() once its plan is cached.

#include <benchmark/benchmark.h>

#include <memory>

#include "blocks.hpp"
#include "dc/worldgen/generator.hpp"
#include "discoveries.hpp"
#include "structures.hpp"
#include "towns.hpp"

using namespace dc;

namespace {

struct Fixture {
    world::BlockRegistry registry;
    game::GameBlocks blocks = game::registerGameBlocks(registry);
    std::shared_ptr<game::TownPass> towns = std::make_shared<game::TownPass>(registry);
    std::shared_ptr<game::StructurePass> structures = std::make_shared<game::StructurePass>(registry, towns);
    std::shared_ptr<game::DiscoveryPass> discoveries =
        std::make_shared<game::DiscoveryPass>(registry, towns, structures);
    worldgen::Generator gen{registry, worldgen::Seed{1}};
    world::ChunkCoord meadow{}, vault{};
    Fixture() {
        const worldgen::GeneratorParams& gp = gen.params();
        for (const game::DiscoveryInfo& d :
             discoveries->areasIn(gen, ivec3(-2000, gp.hellStart, -2000), ivec3(2000, gen.maxSurfaceHeight(), 2000))) {
            if (d.kind == game::DiscoveryKind::CandyMeadow && meadow.v == ivec3(0))
                meadow = world::chunkOf(d.centre);
            if (d.kind == game::DiscoveryKind::VerdigrisVault && vault.v == ivec3(0))
                vault = world::chunkOf(d.centre);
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
        f.discoveries->apply(f.gen, c, chunk);
        benchmark::DoNotOptimize(chunk);
    }
    state.SetItemsProcessed(state.iterations());
}

} // namespace

// A surface chunk with no area: cell lookups only (sites are memoised).
static void BM_DiscoveriesApplyEmpty(benchmark::State& state) { stamp(state, world::ChunkCoord{ivec3(3, 2, 3)}); }
BENCHMARK(BM_DiscoveriesApplyEmpty);

// The centre chunk of a Candy Meadow.
static void BM_DiscoveriesApplyMeadow(benchmark::State& state) { stamp(state, fixture().meadow); }
BENCHMARK(BM_DiscoveriesApplyMeadow);

// The centre chunk of a Verdigris Vault cavern.
static void BM_DiscoveriesApplyVault(benchmark::State& state) { stamp(state, fixture().vault); }
BENCHMARK(BM_DiscoveriesApplyVault);
