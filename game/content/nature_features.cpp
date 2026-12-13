#include "nature_features.hpp"

#include <algorithm>
#include <map>
#include <optional>

namespace dc::game {
namespace {

using world::BlockId;
using world::kAir;

constexpr u64 kTreeSalt = 0x7EE5;
constexpr u64 kPlantSalt = 0x91A7;
constexpr u64 kPocketSalt = 0xC1A9;

bool valid(BlockId b) { return b != world::kInvalidBlock; }

struct Ivec2Less {
    bool operator()(ivec2 a, ivec2 b) const { return a.x != b.x ? a.x < b.x : a.y < b.y; }
};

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

// Tree rules (all decided from the seed and surfaceHeight(), so every chunk a
// tree touches agrees on it):
//   * one candidate per kCell x kCell cell, at least 3 m from its neighbours;
//   * only on grass: above the beach line, never on sand or under water;
//   * only on gentle ground: the four neighbouring columns are within 1 m of
//     the trunk column, so trees never perch on a cliff edge or overhang;
//   * the crown always covers the trunk: the trunk stops one block below the
//     crown's top leaf and every trunk block in the crown has leaves around it;
//   * never on reserved ground (see ReservedGround), whose height another
//     pass changes after surfaceHeight() was taken;
//   * the trunk reaches the ground: where a surface tunnel or cave opening has
//     cut into the ground under it, the trunk grows down (up to kMaxRoot m)
//     until it meets solid ground, across chunk borders.
// Trees are applied in a fixed cell order and only fill air (a trunk may
// replace foliage), so overlapping crowns resolve the same way in every chunk.
void NatureFeatures::trees(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const ivec3 o = coord.origin();
    const i32 sea = g.params().seaLevel;
    constexpr i32 kMaxRoot = 24; // how far a trunk grows down into a hole under it
    const auto floorDiv = [](i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    const i32 cx0 = floorDiv(o.x - kReachXZ, kCell), cx1 = floorDiv(o.x + world::kChunkSize + kReachXZ, kCell);
    const i32 cz0 = floorDiv(o.z - kReachXZ, kCell), cz1 = floorDiv(o.z + world::kChunkSize + kReachXZ, kCell);
    const auto isFoliage = [&](BlockId b) {
        return b != kAir && (b == m_b.oakLeaves || b == m_b.pineNeedles || b == m_b.blackwoodLeaves);
    };
    std::optional<world::ChunkData> above; // terrain of the chunk above, built on demand
    std::map<ivec2, bool, Ivec2Less> aboveIsOpen;
    std::vector<ivec3> reserved;
    if (m_reserved)
        reserved = m_reserved(g, ivec2(o.x - kReachXZ, o.z - kReachXZ),
                              ivec2(o.x + world::kChunkSize - 1 + kReachXZ, o.z + world::kChunkSize - 1 + kReachXZ));
    const auto isReserved = [&](i32 x, i32 z) {
        for (const ivec3& d : reserved) {
            const i64 dx = x - d.x, dz = z - d.y, r = d.z + kReachXZ;
            if (dx * dx + dz * dz <= r * r)
                return true;
        }
        return false;
    };
    const auto putTrunk = [&](ivec3 v, BlockId log) {
        const ivec3 l = v - o;
        if (!world::isLocalInBounds(l))
            return;
        const BlockId cur = chunk.get(l);
        if (cur == kAir || isFoliage(cur))
            chunk.set(l, log);
    };

    for (i32 cz = cz0; cz <= cz1; ++cz)
        for (i32 cx = cx0; cx <= cx1; ++cx) {
            const u64 h = g.hashAt(ivec3(cx, 0, cz), kTreeSalt);
            const i32 x = cx * kCell + 1 + static_cast<i32>(h % (kCell - 2));
            const i32 z = cz * kCell + 1 + static_cast<i32>((h >> 8) % (kCell - 2));
            if (x < o.x - kReachXZ || x >= o.x + world::kChunkSize + kReachXZ || z < o.z - kReachXZ ||
                z >= o.z + world::kChunkSize + kReachXZ)
                continue;
            const u32 roll = static_cast<u32>((h >> 16) % 100);
            if (roll >= 40 || isReserved(x, z)) // cheapest tests first: most cells have no tree
                continue;
            const i32 ground = g.surfaceHeight(x, z);
            if (ground <= sea + 1) // beaches and sea floor stay bare
                continue;
            const i32 alt = ground - sea;
            // Oaks on the lowlands, pines on the hills, blackwood on the highest ridges.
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
            const i32 height = (pine ? 6 : 4) + static_cast<i32>((h >> 24) % 3); // trunk blocks above ground
            const i32 trunkTop = ground + height;
            const i32 crownTop = trunkTop + 1; // a leaf caps the trunk
            if (crownTop < o.y || ground - kMaxRoot >= o.y + world::kChunkSize)
                continue; // tree does not reach this chunk
            // Gentle ground only (checked after the cheap rejections).
            bool steep = false;
            for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)})
                steep = steep || std::abs(g.surfaceHeight(x + d.x, z + d.y) - ground) > 1;
            if (steep)
                continue;

            if (pine) {
                // Tiers that narrow upward: radius 2 and 1 alternating, then 1, then the cap.
                for (i32 y = ground + 3; y <= crownTop; ++y) {
                    const i32 fromTop = crownTop - y;
                    const i32 r = fromTop == 0 ? 0 : fromTop <= 2 ? 1 : (fromTop % 2 == 1 ? 2 : 1);
                    for (i32 dz = -r; dz <= r; ++dz)
                        for (i32 dx = -r; dx <= r; ++dx)
                            if (std::abs(dx) + std::abs(dz) <= r + (r == 2 ? 1 : 0))
                                put(chunk, o, ivec3(x + dx, y, z + dz), leaves);
                }
            } else {
                // Round crown: two wide layers, a narrow one around the trunk top, then a cross cap.
                for (i32 y = trunkTop - 2; y <= crownTop; ++y) {
                    const i32 r = y < trunkTop ? 2 : 1;
                    for (i32 dz = -r; dz <= r; ++dz)
                        for (i32 dx = -r; dx <= r; ++dx) {
                            const bool corner = std::abs(dx) == r && std::abs(dz) == r;
                            if (corner && (y == crownTop || ((h >> (32 + (dx + 2) * 5 + (dz + 2))) & 1u)))
                                continue;
                            put(chunk, o, ivec3(x + dx, y, z + dz), leaves);
                        }
                }
            }
            for (i32 y = ground + 1; y <= trunkTop; ++y)
                putTrunk(ivec3(x, y, z), log);
            // Roots: where a cave or surface tunnel has cut into the ground under
            // the trunk, the trunk grows down through the hole (up to kMaxRoot m)
            // to solid ground. The chunk holding the ground voxel fills from
            // there down while it finds air; when the hole runs on through its
            // bottom face the chunk below carries the column on, after checking
            // (on the terrain above it, rarely needed) that the hole really is
            // open all the way from the ground, not a cave under solid rock.
            if (ground < o.y || ground - kMaxRoot >= o.y + world::kChunkSize || x < o.x || z < o.z ||
                x >= o.x + world::kChunkSize || z >= o.z + world::kChunkSize)
                continue;
            i32 top = ground;
            if (ground >= o.y + world::kChunkSize) {
                top = o.y + world::kChunkSize - 1;
                const BlockId first = chunk.get(ivec3(x, top, z) - o);
                if (first != kAir && !isFoliage(first))
                    continue;
                if (!aboveIsOpen.contains(ivec2(x, z))) {
                    if (!above)
                        above = terrainOnly(g).generate(world::ChunkCoord(coord.v + ivec3(0, 1, 0)));
                    bool open = true;
                    for (i32 y = ground; y >= o.y + world::kChunkSize && open; --y)
                        open = above->get(ivec3(x - o.x, y - o.y - world::kChunkSize, z - o.z)) == kAir;
                    aboveIsOpen[ivec2(x, z)] = open;
                }
                if (!aboveIsOpen[ivec2(x, z)])
                    continue;
            }
            for (i32 y = top; y >= ground - kMaxRoot && y >= o.y; --y) {
                const ivec3 l = ivec3(x, y, z) - o;
                if (!world::isLocalInBounds(l))
                    break;
                const BlockId cur = chunk.get(l);
                if (cur != kAir && !isFoliage(cur))
                    break;
                chunk.set(l, log);
            }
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

const worldgen::Generator& NatureFeatures::terrainOnly(const worldgen::Generator& g) const {
    const std::lock_guard<std::mutex> lock(m_terrainMutex);
    std::unique_ptr<worldgen::Generator>& t = m_terrain[g.seed().value];
    if (!t)
        t = std::make_unique<worldgen::Generator>(*m_registry, g.seed(), g.params());
    return *t;
}

std::shared_ptr<const worldgen::FeaturePass> makeNatureFeatures(const world::BlockRegistry& registry,
                                                                ReservedGround reserved) {
    return std::make_shared<NatureFeatures>(registry, std::move(reserved));
}

} // namespace dc::game
