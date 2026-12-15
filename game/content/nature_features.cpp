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
constexpr u64 kPatchSalt = 0x9A7C;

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
    b.melon = id("melon");
    b.pumpkin = id("pumpkin");
    b.sugarCane = id("sugar_cane");
    b.water = id("water");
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

// Trunk blocks above the ground for a tree of `t` from its cell hash.
i32 treeHeight(Tree t, u64 h) {
    const u32 r24 = static_cast<u32>((h >> 24) % 3);
    switch (t) {
    case Tree::Pine:
    case Tree::Blackwood: return 6 + static_cast<i32>(r24);
    case Tree::Birch: return 5 + static_cast<i32>(r24);
    case Tree::Jungle: return 9 + static_cast<i32>((h >> 26) % 5);
    case Tree::Acacia: return 5 + static_cast<i32>(r24 % 2);
    case Tree::DarkOak: return 4 + static_cast<i32>(r24 % 2);
    default: return 4 + static_cast<i32>(r24);
    }
}

// The crown and trunk of one tree whose trunk rises from (x, ground + 1, z),
// in the order the nature pass applies them: leaf(v) for every crown voxel,
// trunk(v) for every trunk voxel (world positions; roots not included).
// Shared by world generation and saplings growing (TreeGrowth).
template <class Leaf, class Trunk>
void shapeTree(Tree tree, i32 x, i32 ground, i32 z, i32 height, u64 h, Leaf&& leaf, Trunk&& trunk) {
    const i32 trunkTop = ground + height;
    const i32 crownTop = trunkTop + 1; // a leaf caps the trunk
    const bool conifer = tree == Tree::Pine || tree == Tree::Blackwood;
    // A rounded layer of leaves; corners are trimmed by the hash bits.
    const auto disc = [&](ivec3 c, i32 r, u64 bits, bool trimAll) {
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                const i32 d2 = dx * dx + dz * dz;
                if (d2 > r * r + r)
                    continue;
                const bool corner = d2 > r * r;
                if (corner && (trimAll || ((bits >> ((dx + 3) * 7 + (dz + 3)) % 61) & 1u)))
                    continue;
                leaf(ivec3(c.x + dx, c.y, c.z + dz));
            }
    };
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
                        leaf(ivec3(x + dx, y, z + dz));
        }
    } else if (tree == Tree::Acacia) {
        // Trunk leans two blocks one way near the top, then a flat umbrella canopy.
        static constexpr ivec2 kDir[4] = {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)};
        const ivec2 d = kDir[(h >> 40) & 3u];
        const i32 bend = ground + height - 2;
        top = ivec3(x + 2 * d.x, trunkTop, z + 2 * d.y);
        disc(ivec3(top.x, trunkTop + 1, top.z), 3, bits, false);
        disc(ivec3(top.x, trunkTop + 2, top.z), 1, bits, true);
        for (i32 y = ground + 1; y <= bend; ++y)
            trunk(ivec3(x, y, z));
        trunk(ivec3(x + d.x, bend + 1, z + d.y));
        trunk(ivec3(top.x, trunkTop, top.z));
    } else {
        // Round crowns: wider for cherry, dark oak, jungle and swamp oaks.
        const bool wide = tree == Tree::Cherry || tree == Tree::DarkOak ||
                          tree == Tree::Jungle || tree == Tree::SwampOak;
        const i32 R = wide ? 3 : 2;
        const i32 below = tree == Tree::SwampOak || tree == Tree::DarkOak ? 1 : 2;
        for (i32 y = trunkTop - below; y <= crownTop; ++y) {
            const i32 r = y == crownTop ? R - 2 : y < trunkTop ? R : R - 1;
            disc(ivec3(x, y, z), std::max(r, 1), bits >> (y - trunkTop + 2), y == crownTop);
        }
        if (tree == Tree::Jungle) // a side branch with its own tuft halfway up
            disc(ivec3(x + ((bits & 1u) ? 2 : -2), ground + height / 2 + 1, z), 1, bits, true);
    }
    if (tree != Tree::Acacia)
        for (i32 y = ground + 1; y <= trunkTop; ++y)
            trunk(ivec3(x, y, z));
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
            const i32 height = treeHeight(choice.tree, h); // trunk blocks above ground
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

            shapeTree(choice.tree, x, ground, z, height, h, [&](ivec3 v) { put(chunk, o, v, leaves); },
                      [&](ivec3 v) { putTrunk(v, log); });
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
    // Melon and pumpkin patches: at most one per kPatchCell x kPatchCell cell
    // (cells line up with chunks), a disc of radius kPatchRadius inside it,
    // never on reserved (town) ground.
    constexpr i32 kPatchCell = 16;
    constexpr i32 kPatchRadius = 3;
    constexpr i32 kCellsPerChunk = world::kChunkSize / kPatchCell;
    std::array<ivec2, kCellsPerChunk * kCellsPerChunk> patch{};
    std::array<bool, kCellsPerChunk * kCellsPerChunk> hasPatch{};
    bool anyPatch = false;
    if (valid(m_b.melon) || valid(m_b.pumpkin))
        for (i32 cz = 0; cz < kCellsPerChunk; ++cz)
            for (i32 cx = 0; cx < kCellsPerChunk; ++cx) {
                const ivec2 cell((o.x >> 4) + cx, (o.z >> 4) + cz);
                const u64 ph = g.hashAt(ivec3(cell.x, 2, cell.y), kPatchSalt);
                const usize i = static_cast<usize>(cz * kCellsPerChunk + cx);
                hasPatch[i] = ph % kPatchOdds == 0;
                patch[i] = cell * kPatchCell + ivec2(kPatchRadius + 1) +
                           ivec2(static_cast<i32>((ph >> 8) % (kPatchCell - 2 * kPatchRadius - 2)),
                                 static_cast<i32>((ph >> 16) % (kPatchCell - 2 * kPatchRadius - 2)));
                anyPatch = anyPatch || hasPatch[i];
            }
    if (anyPatch && m_reserved) {
        const std::vector<ivec3> reserved = m_reserved(g, ivec2(o.x, o.z), ivec2(o.x, o.z) + ivec2(world::kChunkSize - 1));
        for (usize i = 0; i < patch.size(); ++i)
            for (const ivec3& d : reserved) {
                const i64 dx = patch[i].x - d.x, dz = patch[i].y - d.y, r = d.z + kPatchRadius + 1;
                hasPatch[i] = hasPatch[i] && dx * dx + dz * dz > r * r;
            }
    }
    const auto inPatch = [&](i32 x, i32 z) {
        const usize i = static_cast<usize>((z / kPatchCell) * kCellsPerChunk + x / kPatchCell);
        if (!hasPatch[i])
            return false;
        const i32 dx = o.x + x - patch[i].x, dz = o.z + z - patch[i].y;
        return dx * dx + dz * dz <= kPatchRadius * kPatchRadius;
    };
    for (i32 z = 0; z < world::kChunkSize; ++z)
        for (i32 x = 0; x < world::kChunkSize; ++x) {
            const u64 h = g.hashAt(ivec3(o.x + x, 0, o.z + z), kPlantSalt);
            const u32 roll = static_cast<u32>(h % 1000);
            if (roll >= 400) {
                // The rest of the columns (no table plants more than 40%) may
                // get a food plant: sugar cane by water, a melon or pumpkin in a patch.
                if (cross)
                    foodPlant(g, coord, chunk, dense, x, z, h, anyPatch && inPatch(x, z));
                continue;
            }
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

// Food plants on a column the biome tables left bare: sugar cane (1 to 3
// tall) on grass, dirt or sand with water beside it at the same level, and the
// fruit of a melon (jungles) or pumpkin (meadows, forests, taiga) patch.
void NatureFeatures::foodPlant(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk,
                               const std::array<BlockId, world::kChunkVolume>& dense, i32 x, i32 z, u64 h,
                               bool patch) const {
    using worldgen::Biome;
    const bool caneTry = valid(m_b.sugarCane) && valid(m_b.water) && (h >> 20) % 100 < kSugarCaneChance;
    const bool fruitTry = patch && (h >> 28) % 100 < kPatchFill;
    if (!caneTry && !fruitTry)
        return;
    const auto at = [&](i32 lx, i32 ly, i32 lz) { return dense[world::localIndex(lx, ly, lz)]; };
    i32 y = world::kChunkSize - 2;
    BlockId ground = kAir;
    for (; y >= 0; --y) {
        ground = at(x, y, z);
        if (ground != kAir && !isFoliage(ground))
            break;
    }
    if (y < 0 || at(x, y + 1, z) != kAir)
        return;
    const ivec3 o = coord.origin();
    if (caneTry && (ground == m_b.grass || ground == m_b.dirt || ground == m_b.sand)) {
        bool water = false;
        for (const ivec2 d : {ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1)}) {
            const i32 nx = x + d.x, nz = z + d.y;
            water = water || (nx >= 0 && nz >= 0 && nx < world::kChunkSize && nz < world::kChunkSize &&
                              at(nx, y, nz) == m_b.water);
        }
        if (water) {
            const i32 tall = std::min(1 + static_cast<i32>((h >> 40) % 3), world::kChunkSize - 1 - y);
            for (i32 k = 1; k <= tall && at(x, y + k, z) == kAir; ++k)
                chunk.set(ivec3(x, y + k, z), m_b.sugarCane);
            return;
        }
    }
    if (!fruitTry || (ground != m_b.grass && ground != m_b.podzol))
        return;
    BlockId fruit = kAir;
    switch (g.params().biomes ? g.biomeAt(o.x + x, o.z + z, o.y + y) : Biome::Meadow) {
    case Biome::Jungle: fruit = m_b.melon; break;
    case Biome::Meadow:
    case Biome::Forest:
    case Biome::BirchForest:
    case Biome::DarkForest:
    case Biome::Taiga: fruit = m_b.pumpkin; break;
    default: break;
    }
    if (valid(fruit) && fruit != kAir)
        chunk.set(ivec3(x, y + 1, z), fruit);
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

// --------------------------------------------------------------- saplings ---

namespace {

constexpr f32 kGrowMinSeconds = 180.0f; // a planted sapling becomes a tree after 3..7 minutes
constexpr f32 kGrowMaxSeconds = 420.0f;

class TreeGrowth final : public sim::GrowthRules {
public:
    explicit TreeGrowth(const world::BlockRegistry& r) : m_b(NatureBlocks::find(r)) {
        const auto id = [&](const char* name) { return r.find(name).value_or(world::kInvalidBlock); };
        const auto add = [&](const char* sapling, Tree tree, BlockId log, BlockId leaves) {
            const BlockId b = id(sapling);
            if (valid(b) && valid(log) && valid(leaves))
                m_kinds.push_back({b, tree, log, leaves});
        };
        add("oak_sapling", Tree::Oak, m_b.oakLog, m_b.oakLeaves);
        add("birch_sapling", Tree::Birch, m_b.birchLog, m_b.birchLeaves);
        add("pine_sapling", Tree::Pine, m_b.pineLog, m_b.pineNeedles);
        add("jungle_sapling", Tree::Jungle, m_b.jungleLog, m_b.jungleLeaves);
        add("acacia_sapling", Tree::Acacia, m_b.acaciaLog, m_b.acaciaLeaves);
        add("dark_oak_sapling", Tree::DarkOak, m_b.darkOakLog, m_b.darkOakLeaves);
        add("cherry_sapling", Tree::Cherry, m_b.cherryLog, m_b.cherryLeaves);
        m_soil = {m_b.grass, m_b.dirt, m_b.podzol, m_b.snowyGrass, m_b.mud, id("farmland")};
        // Anything a growing trunk may push through: plants and foliage.
        for (usize i = 1; i < r.size(); ++i) {
            const world::BlockInfo& info = r.info(static_cast<BlockId>(i));
            if (!info.solid && info.fluid == world::Fluid::None)
                m_soft.push_back(static_cast<BlockId>(i));
        }
        for (BlockId b : {m_b.oakLeaves, m_b.pineNeedles, m_b.blackwoodLeaves, m_b.birchLeaves, m_b.jungleLeaves,
                          m_b.acaciaLeaves, m_b.darkOakLeaves, m_b.cherryLeaves})
            if (valid(b))
                m_soft.push_back(b);
    }

    bool grows(BlockId block) const override { return kind(block) != nullptr; }

    f32 growSeconds(BlockId, f32 roll) const override {
        return kGrowMinSeconds + (kGrowMaxSeconds - kGrowMinSeconds) * std::clamp(roll, 0.0f, 1.0f);
    }

    void grow(const std::function<BlockId(ivec3)>& at, ivec3 pos, BlockId block, u64 seed,
              std::vector<std::pair<ivec3, BlockId>>& out) const override {
        const Kind* k = kind(block);
        if (!k)
            return;
        const BlockId below = at(pos - ivec3(0, 1, 0));
        if (std::find(m_soil.begin(), m_soil.end(), below) == m_soil.end() || !valid(below))
            return;
        const i32 height = treeHeight(k->tree, seed);
        // The whole trunk needs room (air, plants or leaves); leaves only fill air.
        bool room = true;
        std::vector<ivec3> trunk, crown;
        shapeTree(k->tree, pos.x, pos.y - 1, pos.z, height, seed, [&](ivec3 v) { crown.push_back(v); },
                  [&](ivec3 v) { trunk.push_back(v); });
        for (const ivec3& v : trunk) {
            const BlockId b = at(v);
            room = room && (v == pos || b == kAir || soft(b));
        }
        if (!room)
            return;
        for (const ivec3& v : crown)
            if (at(v) == kAir && std::find(trunk.begin(), trunk.end(), v) == trunk.end())
                out.emplace_back(v, k->leaves);
        for (const ivec3& v : trunk)
            out.emplace_back(v, k->log);
    }

private:
    struct Kind {
        BlockId sapling;
        Tree tree;
        BlockId log, leaves;
    };
    const Kind* kind(BlockId b) const {
        for (const Kind& k : m_kinds)
            if (k.sapling == b)
                return &k;
        return nullptr;
    }
    bool soft(BlockId b) const { return b != world::kInvalidBlock && std::find(m_soft.begin(), m_soft.end(), b) != m_soft.end(); }

    NatureBlocks m_b;
    std::vector<Kind> m_kinds;
    std::vector<BlockId> m_soil;
    std::vector<BlockId> m_soft;
};

} // namespace

std::shared_ptr<const sim::GrowthRules> makeTreeGrowth(const world::BlockRegistry& registry) {
    return std::make_shared<TreeGrowth>(registry);
}

} // namespace dc::game
