// Maps (workstream P): the server's survey of one sweep row (a carrier's
// 129-column row looked down through flat terrain), and the client building
// a full map panel (128 x 128 pixels, merged into runs) every frame.

#include "dc/world/map.hpp"
#include "dc/world/world.hpp"
#include "explore_hud.hpp"

#include <benchmark/benchmark.h>

using namespace dc;

static void BM_MapSurveyRow(benchmark::State& state) {
    world::BlockRegistry r;
    const world::CoreBlocks core = world::registerCoreBlocks(r);
    world::World w(r);
    for (i32 cx = -3; cx <= 2; ++cx)
        for (i32 cz = -3; cz <= 2; ++cz) {
            w.insertChunk({cx, -1, cz}, world::ChunkData{core.stone});
            w.insertChunk({cx, 0, cz}, world::ChunkData{});
            w.insertChunk({cx, 1, cz}, world::ChunkData{});
            w.insertChunk({cx, 2, cz}, world::ChunkData{});
        }
    world::MapStore map;
    i32 row = 0;
    for (auto _ : state) {
        const i32 z = -64 + row;
        for (i32 x = -64; x <= 64; ++x)
            if (auto top = world::surveyColumn(w, x, z, 96, -128))
                map.set(x, z, *top);
        row = (row + 1) % 129;
    }
    state.SetItemsProcessed(state.iterations() * 129);
}
BENCHMARK(BM_MapSurveyRow);

static void BM_MapPanelFrame(benchmark::State& state) {
    world::BlockRegistry r;
    const world::CoreBlocks core = world::registerCoreBlocks(r);
    world::MapStore map;
    for (i32 x = -80; x < 80; ++x)
        for (i32 z = -80; z < 80; ++z)
            map.set(x, z, world::MapColumn{(x / 9 + z / 7) % 2 ? core.grass : core.sand, static_cast<i16>((x * x + z) / 300)});
    const game::MapPalette palette(r);
    game::ExploreHud hud;
    render::View view;
    game::ExplorePlayer p;
    p.tool = game::ExploreTool::Map;
    p.view = &view;
    std::vector<render::UiQuad> out;
    out.reserve(8192);
    for (auto _ : state) {
        out.clear();
        hud.build(uvec2(1920, 1080), std::span(&p, 1), map, palette, out);
        benchmark::DoNotOptimize(out.data());
    }
    state.counters["quads"] = static_cast<double>(out.size());
}
BENCHMARK(BM_MapPanelFrame);
