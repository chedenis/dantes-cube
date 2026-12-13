#include "nature_features.hpp"

#include <array>
#include <algorithm>
#include <initializer_list>
#include <utility>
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
    b.podzol = id("podzol");
    b.snowyGrass = id("snowy_grass");
    b.redSand = id("red_sand");
    b.mud = id("mud");
    b.birchLog = id("birch_log");
    b.birchLeaves = id("birch_leaves");
    b.jungleLog = id("jungle_log");
    b.jungleLeaves = id("jungle_leaves");
    b.acaciaLog = id("acacia_log");
    b.acaciaLeaves = id("acacia_leaves");
    b.darkOakLog = id("dark_oak_log");
    b.darkOakLeaves = id("dark_oak_leaves");
    b.cherryLog = id("cherry_log");
    b.cherryLeaves = id("cherry_leaves");
    b.cactus = id("cactus");
    b.deadBush = id("dead_bush");
    b.dryGrass = id("dry_grass");
    b.fern = id("fern");
    b.pinkPetals = id("pink_petals");
    b.allium = id("allium");
    b.cornflower = id("cornflower");
    b.bamboo = id("bamboo");
    b.crossPlants = valid(b.tallGrass) && r.shape(b.tallGrass) == world::BlockShape::Cross;
    return b;
}

bool NatureFeatures::isFoliage(BlockId b) const {
    return b != kAir && (b == m_b.oakLeaves || b == m_b.pineNeedles || b == m_b.blackwoodLeaves ||
                         b == m_b.birchLeaves || b == m_b.jungleLeaves || b == m_b.acaciaLeaves ||
                         b == m_b.darkOakLeaves || b == m_b.cherryLeaves);
}

void NatureFeatures::apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const worldgen::GeneratorParams& p = g.params();
    const i32 y0 = coord.origin().y;
    // Only chunks that can hold the surface (jungle trees reach ~16 m above it).
    if (y0 > g.maxSurfaceHeight() + 18 || y0 + world::kChunkSize < p.seaLevel - p.surfaceAmplitude - 8)
        return;
    pockets(g, coord, chunk);
    trees(g, coord, chunk);
    plants(g, coord, chunk);
}

namespace {

enum class Tree : u8 { None, Oak, Birch, Pine, Blackwood, Jungle, Acacia, DarkOak, Cherry, SwampOak };

struct TreeChoice {
    Tree tree = Tree::None;
    u32 chance = 0; // per 100 candidate cells
};

// Which tree a candidate grows, from its biome, altitude above the sea and a
// per-cell roll (0..99). Without biomes: oaks on the lowlands, pines on the
// hills, blackwood on the highest ridges (the single grassland of before).
TreeChoice chooseTree(worldgen::Biome biome, bool biomes, i32 alt, f32 mountains, u32 roll) {
    using worldgen::Biome;
    const auto pick = [&](u32 chance, Tree a, Tree b = Tree::None, u32 bShare = 0) {
        // bShare of the trees (per 100) are b; the rest a.
        return TreeChoice{(roll * 100 / std::max(1u, chance)) % 100 < bShare ? b : a, chance};
    };
    if (!biomes || biome == Biome::Meadow) {
        if (alt > 16 && roll < 12)
            return {Tree::Blackwood, 12};
        if (alt > 10)
            return {Tree::Pine, 40};
        return {Tree::Oak, 22};
    }
    // Conifers on high mountainsides whatever the climate below.
    if (mountains > 0.45f && alt > 26 && biome != Biome::SnowyPeaks)
        return {Tree::Pine, 18};
    switch (biome) {
    case Biome::FlowerField: return pick(4, Tree::Oak, Tree::Birch, 50);
    case Biome::Forest: return pick(55, Tree::Oak, Tree::Birch, 25);
    case Biome::BirchForest: return pick(50, Tree::Birch, Tree::Oak, 10);
    case Biome::DarkForest: return pick(80, Tree::DarkOak, Tree::Blackwood, 12);
    case Biome::CherryGrove: return pick(30, Tree::Cherry);
    case Biome::Taiga: return pick(50, Tree::Pine);
    case Biome::SnowyPlains: return pick(5, Tree::Pine);
    case Biome::Savanna: return pick(9, Tree::Acacia, Tree::Oak, 10);
    case Biome::Jungle: return pick(80, Tree::Jungle, Tree::Oak, 25);
    case Biome::Swamp: return pick(22, Tree::SwampOak);
    default: return {}; // ocean, beach, peaks, desert, badlands
    }
}

} // namespace

// Tree rules (all decided from the seed and surfaceHeight(), so every chunk a
// tree touches agrees on it):
//   * one candidate per kCell x kCell cell, at least 3 m from its neighbours;
//   * species and density come from the column's biome (chooseTree);
//   * only above the beach line, never on sand or under water;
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
    const bool biomes = g.params().biomes;
    constexpr i32 kMaxRoot = 24; // how far a trunk grows down into a hole under it
    const auto floorDiv = [](i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); };
    const i32 cx0 = floorDiv(o.x - kReachXZ, kCell), cx1 = floorDiv(o.x + world::kChunkSize + kReachXZ, kCell);
    const i32 cz0 = floorDiv(o.z - kReachXZ, kCell), cz1 = floorDiv(o.z + world::kChunkSize + kReachXZ, kCell);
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
    // A rounded layer of leaves; corners are trimmed by the hash bits.
    const auto disc = [&](ivec3 c, i32 r, BlockId leaves, u64 bits, bool trimAll) {
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                const i32 d2 = dx * dx + dz * dz;
                if (d2 > r * r + r)
                    continue;
                const bool corner = d2 > r * r;
                if (corner && (trimAll || ((bits >> ((dx + 3) * 7 + (dz + 3)) % 61) & 1u)))
                    continue;
                put(chunk, o, ivec3(c.x + dx, c.y, c.z + dz), leaves);
            }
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
            if (roll >= 80 || isReserved(x, z)) // cheapest tests first: most cells have no tree
                continue;
            const i32 ground = g.surfaceHeight(x, z);
            if (ground <= sea + 1) // beaches and sea floor stay bare
                continue;
            const worldgen::Biome biome = g.biomeAt(x, z, ground);
            const TreeChoice choice =
                chooseTree(biome, biomes, ground - sea, biomes ? g.climateAt(x, z).mountains : 0.0f, roll);
            if (choice.tree == Tree::None || roll >= choice.chance)
                continue;
            BlockId log = m_b.oakLog, leaves = m_b.oakLeaves;
            switch (choice.tree) {
            case Tree::Birch: log = m_b.birchLog, leaves = m_b.birchLeaves; break;
            case Tree::Pine: log = m_b.pineLog, leaves = m_b.pineNeedles; break;
            case Tree::Blackwood: log = m_b.blackwoodLog, leaves = m_b.blackwoodLeaves; break;
            case Tree::Jungle: log = m_b.jungleLog, leaves = m_b.jungleLeaves; break;
            case Tree::Acacia: log = m_b.acaciaLog, leaves = m_b.acaciaLeaves; break;
            case Tree::DarkOak: log = m_b.darkOakLog, leaves = m_b.darkOakLeaves; break;
            case Tree::Cherry: log = m_b.cherryLog, leaves = m_b.cherryLeaves; break;
            default: break;
            }
            if (!valid(log) || !valid(leaves)) {
                log = m_b.oakLog; // a world without the biome woods still grows oaks there
                leaves = m_b.oakLeaves;
            }
            if (!valid(log) || !valid(leaves))
                continue;
            const bool conifer = choice.tree == Tree::Pine || choice.tree == Tree::Blackwood;
            const u32 r24 = static_cast<u32>((h >> 24) % 3);
            i32 height = 4 + static_cast<i32>(r24); // trunk blocks above ground
            switch (choice.tree) {
            case Tree::Pine:
            case Tree::Blackwood: height = 6 + static_cast<i32>(r24); break;
            case Tree::Birch: height = 5 + static_cast<i32>(r24); break;
            case Tree::Jungle: height = 9 + static_cast<i32>((h >> 26) % 5); break;
            case Tree::Acacia: height = 5 + static_cast<i32>(r24 % 2); break;
            case Tree::DarkOak: height = 4 + static_cast<i32>(r24 % 2); break;
            default: break;
            }
            const i32 trunkTop = ground + height;
            const i32 crownTop = trunkTop + 1; // a leaf caps the trunk
            if (crownTop + 1 < o.y || ground - kMaxRoot >= o.y + world::kChunkSize)
                continue; // tree does not reach this chunk
            // Gentle ground only (checked after the cheap rejections).
            bool steep = false;
            for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)})
                steep = steep || std::abs(g.surfaceHeight(x + d.x, z + d.y) - ground) > 1;
            if (steep)
                continue;
            // Lakes and lava pools reshape their banks after surfaceHeight(): no
            // trunks over water or floating crowns there (checked last, it is the dearest).
            if (g.nearWaterFeature(x, z, 4))
                continue;

            const u64 bits = h >> 32;
            ivec3 top(x, trunkTop, z); // last trunk block (the acacia's leans)
            if (conifer) {
                // Tiers that narrow upward: radius 2 and 1 alternating, then 1, then the cap.
                for (i32 y = ground + 3; y <= crownTop; ++y) {
                    const i32 fromTop = crownTop - y;
                    const i32 r = fromTop == 0 ? 0 : fromTop <= 2 ? 1 : (fromTop % 2 == 1 ? 2 : 1);
                    for (i32 dz = -r; dz <= r; ++dz)
                        for (i32 dx = -r; dx <= r; ++dx)
                            if (std::abs(dx) + std::abs(dz) <= r + (r == 2 ? 1 : 0))
                                put(chunk, o, ivec3(x + dx, y, z + dz), leaves);
                }
            } else if (choice.tree == Tree::Acacia) {
                // Trunk leans two blocks one way near the top, then a flat umbrella canopy.
                static constexpr ivec2 kDir[4] = {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)};
                const ivec2 d = kDir[(h >> 40) & 3u];
                const i32 bend = ground + height - 2;
                top = ivec3(x + 2 * d.x, trunkTop, z + 2 * d.y);
                disc(ivec3(top.x, trunkTop + 1, top.z), 3, leaves, bits, false);
                disc(ivec3(top.x, trunkTop + 2, top.z), 1, leaves, bits, true);
                for (i32 y = ground + 1; y <= bend; ++y)
                    putTrunk(ivec3(x, y, z), log);
                putTrunk(ivec3(x + d.x, bend + 1, z + d.y), log);
                putTrunk(ivec3(top.x, trunkTop, top.z), log);
            } else {
                // Round crowns: wider for cherry, dark oak, jungle and swamp oaks.
                const bool wide = choice.tree == Tree::Cherry || choice.tree == Tree::DarkOak ||
                                  choice.tree == Tree::Jungle || choice.tree == Tree::SwampOak;
                const i32 R = wide ? 3 : 2;
                const i32 below = choice.tree == Tree::SwampOak || choice.tree == Tree::DarkOak ? 1 : 2;
                for (i32 y = trunkTop - below; y <= crownTop; ++y) {
                    const i32 r = y == crownTop ? R - 2 : y < trunkTop ? R : R - 1;
                    disc(ivec3(x, y, z), std::max(r, 1), leaves, bits >> (y - trunkTop + 2), y == crownTop);
                }
                if (choice.tree == Tree::Jungle) // a side branch with its own tuft halfway up
                    disc(ivec3(x + ((bits & 1u) ? 2 : -2), ground + height / 2 + 1, z), 1, leaves, bits, true);
            }
            if (choice.tree != Tree::Acacia)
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
            i32 rootTop = ground;
            if (ground >= o.y + world::kChunkSize) {
                rootTop = o.y + world::kChunkSize - 1;
                const BlockId first = chunk.get(ivec3(x, rootTop, z) - o);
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
            for (i32 y = rootTop; y >= ground - kMaxRoot && y >= o.y; --y) {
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

// Plants, per column inside this chunk: on the top soil block with air above,
// picked from the column's biome table (per mille). Tall plants (cactus,
// bamboo) stay inside the chunk so no neighbour has to agree on them.
void NatureFeatures::plants(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    using worldgen::Biome;
    const ivec3 o = coord.origin();
    const bool biomes = g.params().biomes;
    const bool cross = m_b.crossPlants;
    if (chunk.isUniform())
        return; // all air, all stone or all water: nowhere to plant
    // One dense copy for the column scans (ChunkData::get per voxel is slower).
    static thread_local std::array<BlockId, world::kChunkVolume> dense;
    chunk.copyTo(dense);
    const auto at = [&](i32 x, i32 y, i32 z) { return dense[world::localIndex(x, y, z)]; };
    const auto soil = [&](BlockId b) {
        return b != kAir && (b == m_b.grass || b == m_b.podzol || b == m_b.snowyGrass || b == m_b.sand ||
                             b == m_b.redSand || b == m_b.mud);
    };
    for (i32 z = 0; z < world::kChunkSize; ++z)
        for (i32 x = 0; x < world::kChunkSize; ++x) {
            const u64 h = g.hashAt(ivec3(o.x + x, 0, o.z + z), kPlantSalt);
            const u32 roll = static_cast<u32>(h % 1000);
            if (roll >= 400)
                continue; // no table plants more than 40% of its columns
            // Highest block that is not air or foliage; only soil there gets a plant.
            i32 y = world::kChunkSize - 2;
            BlockId ground = kAir;
            for (; y >= 0; --y) {
                ground = at(x, y, z);
                if (ground != kAir && !isFoliage(ground))
                    break;
            }
            if (y < 0 || !soil(ground) || at(x, y + 1, z) != kAir)
                continue;
            if (!cross && ground != m_b.sand && ground != m_b.redSand)
                continue; // only cactus can stand until cross plants are meshed
            const Biome biome = biomes ? g.biomeAt(o.x + x, o.z + z, o.y + y) : Biome::Meadow;
            const bool sandy = ground == m_b.sand || ground == m_b.redSand;
            BlockId plant = kAir;
            i32 tall = 1;
            // Cumulative per-mille table: the first entry whose bound exceeds the roll wins.
            const auto table = [&](std::initializer_list<std::pair<BlockId, u32>> entries) {
                u32 bound = 0;
                for (const auto& [b, permille] : entries) {
                    bound += permille;
                    if (roll < bound) {
                        plant = b;
                        return;
                    }
                }
            };
            switch (biome) {
            case Biome::Desert:
            case Biome::Badlands:
                if (sandy) {
                    table({{m_b.cactus, biome == Biome::Desert ? 6u : 3u}, {m_b.deadBush, biome == Biome::Desert ? 8u : 16u}});
                    if (plant == m_b.cactus)
                        tall = 1 + static_cast<i32>((h >> 12) % 3);
                }
                break;
            case Biome::Beach:
            case Biome::Ocean: break;
            default:
                if (sandy || ground == m_b.snowyGrass)
                    break;
                switch (biome) {
                case Biome::FlowerField:
                    table({{m_b.tallGrass, 60}, {m_b.flowerRed, 45}, {m_b.flowerGold, 45}, {m_b.allium, 35},
                           {m_b.cornflower, 35}});
                    break;
                case Biome::Forest: table({{m_b.tallGrass, 50}, {m_b.fern, 20}, {m_b.flowerRed, 3}}); break;
                case Biome::BirchForest: table({{m_b.tallGrass, 60}, {m_b.flowerGold, 8}, {m_b.allium, 3}}); break;
                case Biome::DarkForest: table({{m_b.fern, 45}, {m_b.tallGrass, 20}}); break;
                case Biome::CherryGrove: table({{m_b.pinkPetals, 140}, {m_b.tallGrass, 30}, {m_b.allium, 8}}); break;
                case Biome::Taiga: table({{m_b.fern, 60}, {m_b.tallGrass, 20}}); break;
                case Biome::Savanna: table({{m_b.dryGrass, 120}, {m_b.tallGrass, 40}}); break;
                case Biome::Jungle:
                    table({{m_b.bamboo, 18}, {m_b.fern, 80}, {m_b.tallGrass, 60}});
                    if (plant == m_b.bamboo)
                        tall = 4 + static_cast<i32>((h >> 12) % 6);
                    break;
                case Biome::Swamp: table({{m_b.tallGrass, 40}, {m_b.fern, 15}}); break;
                default: table({{m_b.tallGrass, 70}, {m_b.flowerRed, 6}, {m_b.flowerGold, 6}}); break; // meadow
                }
                break;
            }
            if (!valid(plant) || plant == kAir || (plant != m_b.cactus && !cross))
                continue;
            if (y + tall >= world::kChunkSize)
                continue; // keep tall plants whole inside this chunk
            for (i32 k = 1; k <= tall; ++k)
                if (at(x, y + k, z) != kAir)
                    tall = k - 1;
            for (i32 k = 1; k <= tall; ++k)
                chunk.set(ivec3(x, y + k, z), plant);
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
