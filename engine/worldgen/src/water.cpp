// Water and lava features stamped after terrain and ores (see internal.hpp).
//
//   * Lakes: on land, sites on an 80 m grid. The water level is one voxel
//     below the lowest terrain on a ring around the site, so the rim holds it;
//     inside, columns no more than a voxel above the level get a bowl carved
//     and filled (higher ground stays as islands and shores).
//   * Surface lava pools: the same bowls, smaller and rarer, filled with
//     lava over a stone floor. Never within 64 m of the origin (spawn).
//   * Cave lava pools: cave air below a pool level inside a flat ellipsoid
//     floods with lava, more often deeper down.
//   * Ocean floor: seaweed stalks, and coral reefs (coral blocks with fans on
//     top) in reef cells of shallow water.
// Only integer maths after the noise samples, so every platform agrees.

#include <algorithm>
#include <cmath>

#include "internal.hpp"
#include "noise.hpp"

namespace dc::worldgen::detail {

using namespace world;

namespace {

constexpr i32 kLakeCell = 80;      // lake / surface pool site grid (metres)
constexpr i32 kLakeMaxRadius = 14;
constexpr i32 kBankWidth = 3;      // metres round a bowl cut down to a one-block bank
constexpr i32 kCaveCellXZ = 48;    // cave lava pool grid
constexpr i32 kCaveCellY = 32;
constexpr i32 kCaveMaxRadius = 12;
constexpr i32 kReefCell = 64;
constexpr i32 kSpawnClear2 = 64 * 64;
constexpr u64 kSaltLake = 0x1A4E5;
constexpr u64 kSaltCave = 0xCA7E1A7A;
constexpr u64 kSaltPlant = 0x5EA3EED;
constexpr u64 kSaltReef = 0xC0124ull;

i32 floorDiv(i32 a, i32 b) { return a / b - ((a % b != 0) && ((a < 0) != (b < 0)) ? 1 : 0); }

// Uniform in [0, 1) from 24 hash bits (exact in float).
f32 unit(u64 h) { return static_cast<f32>(h >> 40) * (1.0f / 16777216.0f); }

struct Bowl {
    ivec3 centre;  // x, z; y = water level
    i32 radius;
    i32 depth;     // deepest point below the water level
    BlockId fluid;
    BlockId floor; // block under the fluid
};

// A carved, filled bowl for one site, or nothing (no site, not on land, or
// the terrain around it does not hold a level).
bool siteBowl(const Generator& gen, const Palette& pal, i32 cx, i32 cz, Bowl& out) {
    const GeneratorParams& P = gen.params();
    const u64 h = gen.hashAt(ivec3(cx, 0, cz), kSaltLake);
    const f32 roll = unit(h);
    const f32 lakeP = 0.30f * P.lakeDensity;
    const f32 lavaP = 0.06f * P.lavaPoolDensity;
    bool lava;
    if (roll < lavaP)
        lava = true;
    else if (roll < lavaP + lakeP)
        lava = false;
    else
        return false;
    const BlockId fluid = lava ? pal.lava : pal.water;
    if (fluid == kAir)
        return false;

    const i32 x = cx * kLakeCell + static_cast<i32>((h >> 8) % static_cast<u64>(kLakeCell - 2 * kLakeMaxRadius)) +
                  kLakeMaxRadius;
    const i32 z = cz * kLakeCell + static_cast<i32>((h >> 20) % static_cast<u64>(kLakeCell - 2 * kLakeMaxRadius)) +
                  kLakeMaxRadius;
    if (x * x + z * z < kSpawnClear2)
        return false; // keep spawn dry
    const i32 radius = lava ? 4 + static_cast<i32>((h >> 32) % 4) : 6 + static_cast<i32>((h >> 32) % 9);
    const i32 centreH = gen.surfaceHeight(x, z);
    if (centreH <= P.seaLevel + 1)
        return false; // oceans already have water

    // Lowest terrain on a ring just outside the bowl: the water stays below it.
    i32 rim = centreH;
    static constexpr i32 kRing[16][2] = {{8, 0}, {7, 3}, {6, 6}, {3, 7}, {0, 8}, {-3, 7}, {-6, 6}, {-7, 3},
                                         {-8, 0}, {-7, -3}, {-6, -6}, {-3, -7}, {0, -8}, {3, -7}, {6, -6}, {7, -3}};
    const i32 ring = radius + 2;
    for (const auto& d : kRing)
        rim = std::min(rim, gen.surfaceHeight(x + d[0] * ring / 8, z + d[1] * ring / 8));
    if (rim <= P.seaLevel + 1 || centreH - rim > 6)
        return false; // too close to the sea, or on a steep slope
    out.centre = ivec3(x, rim - 1, z);
    out.radius = radius;
    out.depth = lava ? 2 : 2 + static_cast<i32>((h >> 44) % 4);
    out.fluid = fluid;
    out.floor = lava ? pal.stone : (((h >> 50) & 1u) != 0 ? pal.clay : pal.sand);
    return true;
}

void stampBowl(std::span<BlockId> blocks, ivec3 o, const Bowl& b, const Columns& cols, const Palette& pal) {
    const i32 r2 = b.radius * b.radius;
    const i32 bank = b.radius + kBankWidth;
    const i32 bank2 = bank * bank;
    const i32 shore = b.centre.y + 1; // the bank's top: one block above the surface
    for (i32 lz = 0; lz < kChunkSize; ++lz)
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const i32 dx = o.x + lx - b.centre.x, dz = o.z + lz - b.centre.z;
            const i32 d2 = dx * dx + dz * dz;
            if (d2 > bank2)
                continue;
            const i32 col = lx + lz * kChunkSize;
            const i32 h = cols.height[col];
            // Higher ground in and round the bowl is cut down to a bank one
            // block above the water, so anyone swimming in can climb out on
            // any side (a lake on a hillside used to have two-block walls).
            // Cave air under the new bank, down to below the deepest water,
            // is filled, so the bank is a solid step and not an overhang and
            // no cave opens into the side of the lake.
            const i32 sealFrom = b.centre.y - b.depth - 2;
            if (h > shore) {
                for (i32 y = std::max(sealFrom, o.y); y <= std::min(h, o.y + kChunkSize - 1); ++y) {
                    BlockId& v = blocks[localIndex(lx, y - o.y, lz)];
                    if (y > shore)
                        v = kAir;
                    else if (y == shore)
                        v = pal.grass;
                    else if (v == kAir)
                        v = pal.dirt;
                }
                continue;
            }
            if (d2 > r2) {
                // The rest of the bank ring holds the water too. A dip below
                // the level between the rim samples is raised to a bank level
                // with the water, and cave air beside the water is filled:
                // left open, the lake's edge stood a block above the ground
                // there with its side showing, and once the water moved it
                // flooded the low ground or poured into the cave.
                for (i32 y = std::max(sealFrom, o.y); y <= std::min(b.centre.y, o.y + kChunkSize - 1); ++y) {
                    BlockId& v = blocks[localIndex(lx, y - o.y, lz)];
                    if (v == pal.water || v == pal.lava)
                        continue; // a neighbouring bowl
                    if (y == b.centre.y && h <= b.centre.y)
                        v = pal.grass; // the bank's top, level with the water
                    else if (v == kAir || (y > h && y < b.centre.y) || (y == h && h < b.centre.y && v == pal.grass))
                        v = pal.dirt;
                }
                continue;
            }
            // Shallow at the edge, deepest in the middle; jitter roughens the shore.
            const i32 jag = cols.jitter[col] > 0.4f ? 1 : 0;
            const i32 depth = std::max(1, (b.depth * (r2 - d2) + r2 - 1) / r2 + jag);
            const i32 bottom = b.centre.y - depth; // floor voxel
            const i32 top = std::max(h, b.centre.y);
            const i32 start = std::min(bottom, h + 1); // fill any dip under the floor
            for (i32 y = std::max(start, o.y); y <= std::min(top, o.y + kChunkSize - 1); ++y) {
                BlockId& v = blocks[localIndex(lx, y - o.y, lz)];
                if (y <= bottom)
                    v = b.floor;
                else if (y <= b.centre.y)
                    v = b.fluid;
                else
                    v = kAir; // a one-voxel shore above the level is cut away
            }
        }
}

void placeBowls(std::span<BlockId> blocks, ivec3 o, const Generator& gen, const Palette& pal, const Columns& cols) {
    const GeneratorParams& P = gen.params();
    // Bowls sit between seaLevel and the highest hill; skip chunks far from that band.
    if (o.y > gen.maxSurfaceHeight() + 1 || o.y + kChunkSize < P.seaLevel - P.surfaceAmplitude - 8)
        return;
    const i32 reach = kLakeMaxRadius + kBankWidth + 2;
    const i32 cx0 = floorDiv(o.x - reach, kLakeCell), cx1 = floorDiv(o.x + kChunkSize + reach, kLakeCell);
    const i32 cz0 = floorDiv(o.z - reach, kLakeCell), cz1 = floorDiv(o.z + kChunkSize + reach, kLakeCell);
    for (i32 cz = cz0; cz <= cz1; ++cz)
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            Bowl b;
            if (!siteBowl(gen, pal, cx, cz, b))
                continue;
            // Bowl bounds against this chunk.
            if (b.centre.x + b.radius < o.x || b.centre.x - b.radius >= o.x + kChunkSize ||
                b.centre.z + b.radius < o.z || b.centre.z - b.radius >= o.z + kChunkSize)
                continue;
            // Banks are cut down from at most 6 m above the rim, plus the hill's own rise.
            if (b.centre.y - b.depth - 1 >= o.y + kChunkSize ||
                b.centre.y + P.surfaceAmplitude + (gen.maxSurfaceHeight() - P.seaLevel - P.surfaceAmplitude) < o.y)
                continue;
            stampBowl(blocks, o, b, cols, pal);
        }
}

void placeCaveLava(std::span<BlockId> blocks, ivec3 o, const Generator& gen, const Palette& pal) {
    const GeneratorParams& P = gen.params();
    if (pal.lava == kAir || P.lavaPoolDensity <= 0.0f)
        return;
    // Between 20 m under the sea and 24 m above the hell crust (hell has its own
    // lava lakes): no pool lies right on the crust, so breaking through into
    // circle 1 never comes up from under lava.
    const i32 top = P.seaLevel - 20, bottom = P.hellStart + 24;
    if (o.y > top || o.y + kChunkSize < bottom)
        return;
    const i32 cx0 = floorDiv(o.x - kCaveMaxRadius, kCaveCellXZ), cx1 = floorDiv(o.x + kChunkSize + kCaveMaxRadius, kCaveCellXZ);
    const i32 cz0 = floorDiv(o.z - kCaveMaxRadius, kCaveCellXZ), cz1 = floorDiv(o.z + kChunkSize + kCaveMaxRadius, kCaveCellXZ);
    const i32 cy0 = floorDiv(o.y, kCaveCellY), cy1 = floorDiv(o.y + kChunkSize + 4, kCaveCellY);
    for (i32 cy = cy0; cy <= cy1; ++cy)
        for (i32 cz = cz0; cz <= cz1; ++cz)
            for (i32 cx = cx0; cx <= cx1; ++cx) {
                const u64 h = gen.hashAt(ivec3(cx, cy, cz), kSaltCave);
                const i32 level = cy * kCaveCellY + static_cast<i32>((h >> 8) % static_cast<u64>(kCaveCellY));
                if (level > top || level < bottom)
                    continue;
                const f32 chance = (level < P.deepStart ? 0.30f : 0.12f) * P.lavaPoolDensity;
                if (unit(h) >= chance)
                    continue;
                const i32 x = cx * kCaveCellXZ + static_cast<i32>((h >> 16) % static_cast<u64>(kCaveCellXZ));
                const i32 z = cz * kCaveCellXZ + static_cast<i32>((h >> 28) % static_cast<u64>(kCaveCellXZ));
                const i32 r = 6 + static_cast<i32>((h >> 40) % static_cast<u64>(kCaveMaxRadius - 5));
                const i32 r2 = r * r;
                const i32 y0 = std::max(level - 4, o.y), y1 = std::min(level, o.y + kChunkSize - 1);
                for (i32 y = y0; y <= y1; ++y)
                    for (i32 lz = std::max(0, z - r - o.z); lz <= std::min(kChunkSize - 1, z + r - o.z); ++lz)
                        for (i32 lx = std::max(0, x - r - o.x); lx <= std::min(kChunkSize - 1, x + r - o.x); ++lx) {
                            const i32 dx = o.x + lx - x, dz = o.z + lz - z;
                            if (dx * dx + dz * dz > r2)
                                continue;
                            BlockId& v = blocks[localIndex(lx, y - o.y, lz)];
                            if (v == kAir)
                                v = pal.lava;
                        }
            }
}

void placeSeaLife(std::span<BlockId> blocks, ivec3 o, const Generator& gen, const Palette& pal, const Columns& cols) {
    const GeneratorParams& P = gen.params();
    if (pal.water == kAir || o.y > P.seaLevel || o.y + kChunkSize < P.seaLevel - P.surfaceAmplitude - 1)
        return;
    for (i32 lz = 0; lz < kChunkSize; ++lz)
        for (i32 lx = 0; lx < kChunkSize; ++lx) {
            const i32 col = lx + lz * kChunkSize;
            const i32 floorY = cols.height[col];
            const i32 depth = P.seaLevel - floorY; // water voxels above the floor
            if (depth < 2)
                continue;
            const i32 x = o.x + lx, z = o.z + lz;
            const u64 h = gen.hashAt(ivec3(x, 0, z), kSaltPlant);
            auto write = [&](i32 y, BlockId b, BlockId expect) {
                if (y < o.y || y >= o.y + kChunkSize)
                    return;
                BlockId& v = blocks[localIndex(lx, y - o.y, lz)];
                if (v == expect)
                    v = b;
            };
            auto floorWrite = [&](BlockId b) {
                if (floorY < o.y || floorY >= o.y + kChunkSize)
                    return;
                BlockId& v = blocks[localIndex(lx, floorY - o.y, lz)];
                if (v == pal.sand || v == pal.gravel || v == pal.clay)
                    v = b;
            };

            const u64 reef = gen.hashAt(ivec3(floorDiv(x, kReefCell), 1, floorDiv(z, kReefCell)), kSaltReef);
            const bool reefCell = unit(reef) < 0.35f * P.coralDensity && depth >= 2 && depth <= 12;
            if (reefCell && unit(h) < 0.55f) {
                // Colour patches about 6 m across inside the reef.
                const u64 patch = gen.hashAt(ivec3(floorDiv(x, 6), 2, floorDiv(z, 6)), kSaltReef);
                const usize colour = static_cast<usize>((patch >> 8) % 4);
                floorWrite(pal.coralBlock[colour]);
                const f32 grow = unit(h >> 3);
                i32 y = floorY + 1;
                if (grow < 0.25f && depth >= 4) {
                    write(y++, pal.coralBlock[colour], pal.water);
                    if (grow < 0.08f && depth >= 6)
                        write(y++, pal.coralBlock[(colour + 1) % 4], pal.water);
                }
                if (unit(h >> 11) < 0.35f && y < P.seaLevel)
                    write(y, pal.coralFan[static_cast<usize>((h >> 30) % 4)], pal.water);
                continue;
            }
            if (depth >= 3 && unit(h >> 5) < 0.10f * P.seaweedDensity) {
                const i32 tall = 1 + static_cast<i32>((h >> 24) % static_cast<u64>(std::min(depth - 2, 6)));
                for (i32 k = 1; k <= tall; ++k)
                    write(floorY + k, pal.seaweed, pal.water);
            }
        }
}

} // namespace

void placeWaterFeatures(std::span<BlockId> blocks, ChunkCoord coord, const Generator& gen, const Palette& pal,
                        const Columns& cols) {
    const ivec3 o = coord.origin();
    placeBowls(blocks, o, gen, pal, cols);
    placeCaveLava(blocks, o, gen, pal);
    placeSeaLife(blocks, o, gen, pal, cols);
}

} // namespace dc::worldgen::detail

namespace dc::worldgen {

bool Generator::nearWaterFeature(i32 x, i32 z, i32 margin) const {
    using namespace detail;
    const Palette pal = makePalette(m_blocks, m_extra);
    const i32 reach = kLakeMaxRadius + kBankWidth + margin;
    for (i32 cz = floorDiv(z - reach, kLakeCell); cz <= floorDiv(z + reach, kLakeCell); ++cz)
        for (i32 cx = floorDiv(x - reach, kLakeCell); cx <= floorDiv(x + reach, kLakeCell); ++cx) {
            Bowl b;
            if (!siteBowl(*this, pal, cx, cz, b))
                continue;
            const i32 dx = x - b.centre.x, dz = z - b.centre.z, r = b.radius + kBankWidth + margin;
            if (dx * dx + dz * dz <= r * r)
                return true;
        }
    return false;
}

} // namespace dc::worldgen
