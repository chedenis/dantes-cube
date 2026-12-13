#include "nature_features.hpp"

#include <algorithm>

namespace dc::game {
namespace {

using world::BlockId;
using world::kAir;

constexpr u64 kTreeSalt = 0x7EE5;
constexpr u64 kPlantSalt = 0x91A7;
constexpr u64 kPocketSalt = 0xC1A9;

bool valid(BlockId b) { return b != world::kInvalidBlock; }

// Writes `b` at world voxel `v` if it falls in this chunk and the spot is air
// (or, with replaceLeaves, foliage), so features never cut into terrain.
void put(world::ChunkData& chunk, ivec3 origin, ivec3 v, BlockId b, BlockId leavesA = world::kInvalidBlock) {
    const ivec3 l = v - origin;
    if (!world::isLocalInBounds(l) || !valid(b))
        return;
    const BlockId cur = chunk.get(l);
    if (cur == kAir || (valid(leavesA) && cur == leavesA))
        chunk.set(l, b);
}

} // namespace

NatureBlocks NatureBlocks::find(const world::BlockRegistry& r) {
    auto id = [&](const char* name) { return r.find(name).value_or(world::kInvalidBlock); };
    NatureBlocks b;
    b.grass = id("grass");
    b.dirt = id("dirt");
    b.sand = id("sand");
    b.oakLog = id("oak_log");
    b.oakLeaves = id("oak_leaves");
    b.pineLog = id("pine_log");
    b.pineNeedles = id("pine_needles");
    b.blackwoodLog = id("blackwood_log");
    b.blackwoodLeaves = id("blackwood_leaves");
    if (!valid(b.blackwoodLeaves))
        b.blackwoodLeaves = b.pineNeedles; // dark trees borrow needles until they get their own foliage
    b.gravel = id("gravel");
    b.clay = id("clay");
    b.tallGrass = id("tall_grass");
    b.flowerRed = id("flower_red");
    b.flowerGold = id("flower_gold");
    return b;
}

void NatureFeatures::apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const worldgen::GeneratorParams& p = g.params();
    const i32 y0 = coord.origin().y;
    // Only chunks that can hold the surface (trees reach ~10 m above it).
    if (y0 > p.seaLevel + p.surfaceAmplitude + 12 || y0 + world::kChunkSize < p.seaLevel - p.surfaceAmplitude - 8)
        return;
    pockets(g, coord, chunk);
    trees(g, coord, chunk);
    plants(g, coord, chunk);
}

void NatureFeatures::trees(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const ivec3 o = coord.origin();
    const i32 sea = g.params().seaLevel;
    constexpr i32 kReachXZ = 3; // canopy radius + margin
    const i32 cx0 = (o.x - kReachXZ) >= 0 ? (o.x - kReachXZ) / kCell : (o.x - kReachXZ - kCell + 1) / kCell;
    const i32 cz0 = (o.z - kReachXZ) >= 0 ? (o.z - kReachXZ) / kCell : (o.z - kReachXZ - kCell + 1) / kCell;
    const i32 cx1 = (o.x + world::kChunkSize + kReachXZ) / kCell + 1;
    const i32 cz1 = (o.z + world::kChunkSize + kReachXZ) / kCell + 1;
    for (i32 cz = cz0; cz <= cz1; ++cz)
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            const u64 h = g.hashAt(ivec3(cx, 0, cz), kTreeSalt);
            const i32 x = cx * kCell + 1 + static_cast<i32>(h % (kCell - 2));
            const i32 z = cz * kCell + 1 + static_cast<i32>((h >> 8) % (kCell - 2));
            if (x < o.x - kReachXZ || x >= o.x + world::kChunkSize + kReachXZ || z < o.z - kReachXZ ||
                z >= o.z + world::kChunkSize + kReachXZ)
                continue;
            const i32 ground = g.surfaceHeight(x, z);
            if (ground <= sea + 1) // beaches and sea floor stay bare
                continue;
            const u32 roll = static_cast<u32>((h >> 16) % 100);
            const i32 alt = ground - sea;
            // Forests thin out on the lowlands, pines take the hills, blackwood the highest ridges.
            BlockId log = m_b.oakLog, leaves = m_b.oakLeaves;
            bool pine = false;
            u32 chance = 22;
            if (alt > 16 && roll < 12 && valid(m_b.blackwoodLog)) {
                log = m_b.blackwoodLog;
                leaves = m_b.blackwoodLeaves;
                pine = true;
            } else if (alt > 10) {
                log = m_b.pineLog;
                leaves = m_b.pineNeedles;
                pine = true;
                chance = 40;
            }
            if (roll >= chance || !valid(log) || !valid(leaves))
                continue;
            const i32 height = (pine ? 6 : 4) + static_cast<i32>((h >> 24) % 3);
            const i32 top = ground + height;
            if (top + 2 < o.y || ground + 1 >= o.y + world::kChunkSize + 1)
                continue;
            if (pine) {
                // Cone: wide near the bottom of the crown, a spike on top.
                for (i32 y = ground + 3; y <= top + 1; ++y) {
                    const i32 r = y >= top ? 0 : (top - y) >= 3 ? 2 : 1;
                    for (i32 dz = -r; dz <= r; ++dz)
                        for (i32 dx = -r; dx <= r; ++dx)
                            if (std::abs(dx) + std::abs(dz) <= r + (r == 2 ? 1 : 0))
                                put(chunk, o, ivec3(x + dx, y, z + dz), leaves);
                }
            } else {
                // Round crown: two wide layers then two narrow ones.
                for (i32 y = top - 2; y <= top + 1; ++y) {
                    const i32 r = y <= top - 1 ? 2 : 1;
                    for (i32 dz = -r; dz <= r; ++dz)
                        for (i32 dx = -r; dx <= r; ++dx) {
                            const bool corner = std::abs(dx) == r && std::abs(dz) == r;
                            if (corner && ((h >> (32 + (dx + 2) * 5 + (dz + 2))) & 1u))
                                continue;
                            put(chunk, o, ivec3(x + dx, y, z + dz), leaves);
                        }
                }
            }
            for (i32 y = ground + 1; y <= top; ++y)
                put(chunk, o, ivec3(x, y, z), log, leaves); // the trunk wins over its own leaves
        }
}

void NatureFeatures::plants(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    if (!valid(m_b.grass) || (!valid(m_b.tallGrass) && !valid(m_b.flowerRed) && !valid(m_b.flowerGold)))
        return;
    const ivec3 o = coord.origin();
    for (i32 z = 0; z < world::kChunkSize; ++z)
        for (i32 x = 0; x < world::kChunkSize; ++x) {
            const u64 h = g.hashAt(ivec3(o.x + x, 0, o.z + z), kPlantSalt);
            const u32 roll = static_cast<u32>(h % 1000);
            BlockId plant = roll < 70 ? m_b.tallGrass : roll < 76 ? m_b.flowerRed : roll < 82 ? m_b.flowerGold : kAir;
            if (!valid(plant) || plant == kAir)
                continue;
            // Top grass block with air above it inside this chunk.
            for (i32 y = world::kChunkSize - 2; y >= 0; --y) {
                if (chunk.get(ivec3(x, y, z)) != m_b.grass)
                    continue;
                if (chunk.get(ivec3(x, y + 1, z)) == kAir)
                    chunk.set(ivec3(x, y + 1, z), plant);
                break;
            }
        }
}

void NatureFeatures::pockets(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    // Blobs on a 16 m grid: gravel replaces dirt, clay replaces sand.
    constexpr i32 kGrid = 16;
    constexpr i32 kMaxR = 3;
    const ivec3 o = coord.origin();
    const i32 sea = g.params().seaLevel;
    for (i32 cz = (o.z >> 4) - 1; cz <= ((o.z + world::kChunkSize) >> 4); ++cz)
        for (i32 cx = (o.x >> 4) - 1; cx <= ((o.x + world::kChunkSize) >> 4); ++cx) {
            const u64 h = g.hashAt(ivec3(cx, 1, cz), kPocketSalt);
            if (h % 3 == 0)
                continue;
            const i32 x = cx * kGrid + static_cast<i32>((h >> 8) % kGrid);
            const i32 z = cz * kGrid + static_cast<i32>((h >> 16) % kGrid);
            const i32 ground = g.surfaceHeight(x, z);
            const bool beach = ground <= sea + 1;
            const BlockId from = beach ? m_b.sand : m_b.dirt;
            const BlockId to = beach ? m_b.clay : m_b.gravel;
            if (!valid(from) || !valid(to))
                continue;
            const i32 cy = ground - 1 - static_cast<i32>((h >> 24) % 2);
            const i32 r = 2 + static_cast<i32>((h >> 28) % (kMaxR - 1));
            for (i32 dy = -r; dy <= r; ++dy)
                for (i32 dz = -r; dz <= r; ++dz)
                    for (i32 dx = -r; dx <= r; ++dx) {
                        if (dx * dx + dy * dy * 2 + dz * dz > r * r)
                            continue;
                        const ivec3 l = ivec3(x + dx, cy + dy, z + dz) - o;
                        if (world::isLocalInBounds(l) && chunk.get(l) == from)
                            chunk.set(l, to);
                    }
        }
}

std::shared_ptr<const worldgen::FeaturePass> makeNatureFeatures(const world::BlockRegistry& registry) {
    return std::make_shared<NatureFeatures>(NatureBlocks::find(registry));
}

} // namespace dc::game
