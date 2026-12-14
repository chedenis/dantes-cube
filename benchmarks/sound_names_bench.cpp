// SoundEvent -> sound name and request (game/client/sound_events.*): runs for
// every footstep, dig tick and creature call each frame.
#include <benchmark/benchmark.h>

#include "blocks.hpp"
#include "dc/creatures/catalog.hpp"
#include "sound_events.hpp"

using namespace dc;

static void BM_SoundNameAndRequest(benchmark::State& state) {
    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);
    game::BlockMaterials m = game::BlockMaterials::parse("grass = grass_block* *grass*\nstone = stone cobble*\n"
                                                         "wood = *_planks *_log\ndirt = dirt* farmland\n");
    m.resolve(blocks);
    const std::vector<std::string> arch = game::archetypeNames(creatures::defaultCatalog());
    std::string buf;
    buf.reserve(64);
    std::vector<client::SoundEvent> events;
    for (u32 i = 0; i < 64; ++i) {
        client::SoundEvent e;
        e.kind = static_cast<client::SoundKind>(i % (static_cast<u32>(client::SoundKind::ToolBreak) + 1));
        e.block = static_cast<world::BlockId>(i % blocks.size());
        e.archetype = static_cast<u16>(i % arch.size());
        e.local = i % 3 == 0 ? 0u : client::kNoLocalPlayer;
        events.push_back(e);
    }
    for (auto _ : state)
        for (const client::SoundEvent& e : events) {
            audio::SoundRequest r = game::toRequest(e, game::soundName(e, m, arch, buf), 1);
            benchmark::DoNotOptimize(r);
        }
    state.SetItemsProcessed(state.iterations() * static_cast<int64_t>(events.size()));
}
BENCHMARK(BM_SoundNameAndRequest);
