#include "noise.hpp"

namespace dc::worldgen {

namespace {

FastNoise::SmartNode<> fbm(float scale, int octaves) {
    auto simplex = FastNoise::New<FastNoise::Simplex>();
    simplex->SetScale(scale);
    auto f = FastNoise::New<FastNoise::FractalFBm>();
    f->SetSource(simplex);
    f->SetOctaveCount(octaves);
    f->SetGain(0.5f);
    f->SetLacunarity(2.0f);
    return f;
}

FastNoise::SmartNode<> simplex(float scale) {
    auto s = FastNoise::New<FastNoise::Simplex>();
    s->SetScale(scale);
    return s;
}

} // namespace

Generator::Noise::Noise(u64 s)
    : height(fbm(192.0f, 5)), jitter(simplex(24.0f)), cheese(fbm(64.0f, 2)), tunnel(simplex(56.0f)),
      hell(fbm(96.0f, 2)), heightSeed(detail::fieldSeed(s, 1)), jitterSeed(detail::fieldSeed(s, 2)),
      cheeseSeed(detail::fieldSeed(s, 3)), tunnelSeedA(detail::fieldSeed(s, 4)), tunnelSeedB(detail::fieldSeed(s, 5)),
      hellSeed(detail::fieldSeed(s, 6)) {}

} // namespace dc::worldgen
