// WS0 stub: flat layered world (grass at y = -1, dirt, stone, hellrock below
// hellStart). WS5 replaces generate()/surfaceHeight() with FastNoise2 terrain,
// caves and ores.

#include "dc/worldgen/generator.hpp"

#include "dc/core/profile.hpp"

namespace dc::worldgen {

Generator::Generator(const world::BlockRegistry& registry, Seed seed, const GeneratorParams& params)
    : m_seed(seed), m_params(params) {
    auto id = [&](std::string_view n) { return registry.find(n).value_or(world::kAir); };
    m_blocks.stone = id("stone");
    m_blocks.dirt = id("dirt");
    m_blocks.grass = id("grass");
    m_blocks.sand = id("sand");
    m_blocks.hellrock = id("hellrock");
}

Stratum Generator::stratumAt(i32 y) const {
    if (y >= m_params.seaLevel + m_params.surfaceAmplitude)
        return Stratum::Sky;
    if (y >= m_params.seaLevel - m_params.surfaceAmplitude)
        return Stratum::Surface;
    if (y >= m_params.deepStart)
        return Stratum::Stone;
    if (y >= m_params.hellStart)
        return Stratum::Deep;
    return Stratum::Hell;
}

i32 Generator::surfaceHeight(i32, i32) const { return m_params.seaLevel - 1; }

world::ChunkData Generator::generate(world::ChunkCoord coord) const {
    DC_PROFILE_ZONE();
    using namespace world;
    const i32 y0 = coord.origin().y;
    const i32 top = m_params.seaLevel - 1;
    if (y0 > top)
        return ChunkData(kAir);
    if (y0 + kChunkSize - 1 < m_params.hellStart)
        return ChunkData(m_blocks.hellrock);
    if (y0 + kChunkSize - 1 < top - m_params.stoneDepth && y0 >= m_params.hellStart)
        return ChunkData(m_blocks.stone);

    ChunkData c;
    for (i32 ly = 0; ly < kChunkSize; ++ly) {
        const i32 y = y0 + ly;
        BlockId id = kAir;
        if (y == top)
            id = m_blocks.grass;
        else if (y < top && y >= top - m_params.stoneDepth)
            id = m_blocks.dirt;
        else if (y < top && y >= m_params.hellStart)
            id = m_blocks.stone;
        else if (y < m_params.hellStart)
            id = m_blocks.hellrock;
        if (id == kAir)
            continue;
        for (i32 lz = 0; lz < kChunkSize; ++lz)
            for (i32 lx = 0; lx < kChunkSize; ++lx)
                c.set(localIndex(lx, ly, lz), id);
    }
    return c;
}

std::string_view toString(Stratum s) {
    switch (s) {
    case Stratum::Sky: return "sky";
    case Stratum::Surface: return "surface";
    case Stratum::Stone: return "stone";
    case Stratum::Deep: return "deep";
    case Stratum::Hell: return "hell";
    }
    return "?";
}

} // namespace dc::worldgen
