// Sign text, every frame on the client: a town's worth of signs (64, all four
// lines full) turned into font quads for four split-screen views.

#include "sign_quads.hpp"
#include "dc/world/shapes.hpp"
#include "dc/world/world.hpp"

#include <benchmark/benchmark.h>

using namespace dc;

static void BM_SignTextFrame(benchmark::State& state) {
    world::BlockRegistry r;
    world::registerCoreBlocks(r);
    world::BlockDesc d = world::BlockDesc::uniform("bench_sign", "stone");
    d.shape = world::BlockShape::Sign;
    const world::BlockId sign = world::addShapedFamily(r, d);
    world::World w(r);
    w.insertChunk({0, 0, 0}, world::ChunkData{});
    world::SignStore store;
    for (i32 i = 0; i < 64; ++i) {
        const ivec3 v(i % 8 * 4, 1, i / 8 * 4);
        w.setBlock(v, world::shapedVariant(r, sign, static_cast<world::Facing>(i % 4), (i & 4) != 0));
        store.set(v, {"Welcome to the", "town of Honey-", "ford, home of", "the best pies!"});
    }
    const std::vector<vec3> eyes = {vec3(16, 2, 16), vec3(4, 2, 4), vec3(28, 2, 28), vec3(40, 2, 16)};
    std::vector<render::WorldQuad> quads;
    quads.reserve(64 * 60);
    for (auto _ : state) {
        quads.clear();
        client::appendSignTexts(quads, w, store, eyes);
        benchmark::DoNotOptimize(quads.data());
    }
    state.counters["quads"] = static_cast<double>(quads.size());
}
BENCHMARK(BM_SignTextFrame);
