// Music director: runs every frame (zone check plus fade step).

#include <benchmark/benchmark.h>

#include "dc/audio/music.hpp"

using namespace dc::audio;

static void BM_MusicDirectorFrame(benchmark::State& state) {
    MusicDirector d(MusicTable::parse("default = a.mp3 0.6\nmenu = a.mp3\noverworld = a.mp3\ncaves = b.mp3\n"), 3.0f);
    int frame = 0;
    for (auto _ : state) {
        // Mostly the same zone, with a crossfade every few seconds.
        d.setZone((++frame / 200) % 2 ? "caves" : "overworld.forest");
        d.update(1.0f / 60.0f);
        benchmark::DoNotOptimize(d.voices().data());
    }
}
BENCHMARK(BM_MusicDirectorFrame);
