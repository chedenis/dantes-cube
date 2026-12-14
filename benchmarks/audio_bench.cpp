// Music director and sound effects mixer: both run every frame.

#include <benchmark/benchmark.h>

#include <cmath>

#include "dc/audio/music.hpp"
#include "dc/audio/sfx.hpp"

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

// Sound effects: a busy split screen frame, ~64 requests across 4 listeners
// (steps, digging, creatures), then the per-frame update.
static void BM_SfxMixerFrame(benchmark::State& state) {
    SfxMixer m(SoundBank::parse("step = s1.wav s2.wav s3.wav s4.wav gap=0\n"
                                "step.grass = g1.wav g2.wav g3.wav gap=0\n"
                                "block.hit = h1.wav h2.wav voices=8 gap=0\n"
                                "block.break.stone = b1.wav b2.wav b3.wav\n"
                                "creature.idle = c1.wav c2.wav range=16\n"
                                "ui.click = click.wav gain=0.5\n"));
    Listener ls[4];
    for (int i = 0; i < 4; ++i)
        ls[i].position = {static_cast<float>(i) * 20.0f, 64.0f, 0.0f};
    m.setListeners(ls);
    const char* names[] = {"step.grass", "step.stone", "block.hit.dirt", "block.break.stone", "creature.idle.chicken",
                           "ui.click", "swim", "creature.idle.rabbit"};
    unsigned frame = 0;
    for (auto _ : state) {
        ++frame;
        for (unsigned i = 0; i < 64; ++i) {
            SoundRequest r;
            r.name = names[(i + frame) % 8];
            const float a = static_cast<float>(i * 7 + frame);
            r.position = dc::vec3{static_cast<float>(i % 4) * 20.0f + 10.0f * std::sin(a), 64.0f,
                                  10.0f * std::cos(a)};
            benchmark::DoNotOptimize(m.play(r));
        }
        m.update(1.0f / 60.0f);
        benchmark::DoNotOptimize(m.voices().data());
    }
}
BENCHMARK(BM_SfxMixerFrame);
