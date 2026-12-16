#include "structures.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>

#include "dc/core/hash.hpp"
#include "dc/world/coords.hpp"
#include "towns.hpp"

namespace dc::game {

using world::BlockId;
using world::kInvalidBlock;

namespace {

constexpr u64 kSaltDungeon = 0x44756E67656F6E31ull;   // "Dungeon1"
constexpr u64 kSaltMineshaft = 0x4D696E6573686631ull; // "Mineshf1"
constexpr u64 kSaltRuin = 0x5275696E73303031ull;      // "Ruins001"
constexpr u64 kSaltCatacomb = 0x436174616331ull;      // "Catac1"
constexpr u64 kSaltShipwreck = 0x5368697077726B31ull; // "Shipwrk1"
constexpr u64 kSaltVoxel = 0x566F78656C4D6978ull;     // per-voxel material mix

struct Rng {
    u64 s;
    u64 next() {
        s += 0x9E3779B97F4A7C15ull;
        return mix64(s);
    }
    // Uniform integer in [lo, hi].
    i32 range(i32 lo, i32 hi) {
        return lo + static_cast<i32>(next() % static_cast<u64>(hi - lo + 1));
    }
    bool chance(f32 p) { return static_cast<f32>(next() >> 40) * (1.0f / 16777216.0f) < p; }
};

i32 floorDiv(i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

bool overlaps(ivec3 alo, ivec3 ahi, ivec3 blo, ivec3 bhi) {
    return alo.x <= bhi.x && ahi.x >= blo.x && alo.y <= bhi.y && ahi.y >= blo.y && alo.z <= bhi.z &&
           ahi.z >= blo.z;
}

// Horizontal directions: +X, +Z, -X, -Z (turning left adds 1).
constexpr std::array<ivec3, 4> kDirs{ivec3(1, 0, 0), ivec3(0, 0, 1), ivec3(-1, 0, 0), ivec3(0, 0, -1)};
ivec3 lateralOf(ivec3 d) { return ivec3(-d.z, 0, d.x); }

} // namespace

// A material: block a, or b / c for a share of voxels (picked by a hash of the voxel).
struct Mat {
    BlockId a = kInvalidBlock;
    BlockId b = kInvalidBlock;
    u8 pb = 0;
    BlockId c = kInvalidBlock;
    u8 pc = 0;
    BlockId pick(u64 h) const {
        const u32 r = static_cast<u32>(h % 100u);
        if (c != kInvalidBlock && r < pc)
            return c;
        if (b != kInvalidBlock && r < static_cast<u32>(pc) + pb)
            return b;
        return a;
    }
};

enum class Mode : u8 {
    Set,   // always
    Solid, // only over blocks that are not air (walls keep cave openings, but seal fluids)
    Air,   // only over air, fluids and plants (plank bridges, foundations)
};

struct Op {
    ivec3 lo{0}, hi{0};
    Mat mat;
    Mode mode = Mode::Set;
};

struct StructurePass::Plan {
    StructureInfo info;
    std::vector<Op> ops;

    void add(ivec3 a, ivec3 b, Mat m, Mode mode = Mode::Set) {
        const ivec3 lo = glm::min(a, b), hi = glm::max(a, b);
        if (m.a == kInvalidBlock)
            return;
        if (ops.empty()) {
            info.lo = lo;
            info.hi = hi;
        } else {
            info.lo = glm::min(info.lo, lo);
            info.hi = glm::max(info.hi, hi);
        }
        ops.push_back({lo, hi, m, mode});
    }
    void set(ivec3 p, Mat m, Mode mode = Mode::Set) { add(p, p, m, mode); }
    // Chests and spawners go in after everything else, so no later corridor
    // or room of the same structure carves them away.
    void place(ivec3 p, Mat m) {
        add(p, p, m);
        last.push_back(ops.back());
        ops.pop_back();
    }
    std::vector<Op> last;
};

struct StructurePass::Impl {
    const world::BlockRegistry* registry = nullptr;
    std::shared_ptr<const TownPass> towns;

    Mat air, cobble, deepWall, crypt, cryptFloor, ruinWall, desertWall, floorMix, plank, fence, dirt, chest;
    Mat water, hull, deck, cabinWall, mast, sail, rail;
    // Shipwreck furnishings (any may be missing: then left out).
    BlockId barrel = kInvalidBlock, lantern = kInvalidBlock, bed = kInvalidBlock, carpet = kInvalidBlock;
    BlockId bookshelf = kInvalidBlock, chartTable = kInvalidBlock, bell = kInvalidBlock;
    std::array<BlockId, 4> shipDoor{kInvalidBlock, kInvalidBlock, kInvalidBlock, kInvalidBlock};    // by Facing
    std::array<BlockId, 4> shipDoorTop{kInvalidBlock, kInvalidBlock, kInvalidBlock, kInvalidBlock};
    std::array<BlockId, 4> painting{kInvalidBlock, kInvalidBlock, kInvalidBlock, kInvalidBlock};
    BlockId spawnerGloomling = kInvalidBlock, spawnerBoneKnight = kInvalidBlock;
    std::array<BlockId, 4> ladder{kInvalidBlock, kInvalidBlock, kInvalidBlock, kInvalidBlock}; // facing N E S W

    BlockId find(std::string_view name, BlockId fallback = kInvalidBlock) const {
        return registry->find(name).value_or(fallback);
    }
    bool solid(BlockId b) const { return b < registry->size() && registry->info(b).solid; }
};

namespace {

using Plan = StructurePass::Plan;
using Impl = StructurePass::Impl;

// ---- dungeons ----------------------------------------------------------------

std::optional<Plan> planDungeon(const Impl& im, const StructureParams& prm, const worldgen::Generator& g,
                                ivec3 cell) {
    Rng rng{g.hashAt(cell, kSaltDungeon)};
    if (!rng.chance(prm.dungeonChance))
        return std::nullopt;
    const i32 S = prm.dungeonCell, V = prm.dungeonLayer;
    const i32 hx = rng.range(2, 3), hz = rng.range(2, 3);
    const ivec3 c(cell.x * S + rng.range(8, S - 9), cell.y * V + rng.range(1, V - 8), cell.z * S + rng.range(8, S - 9));
    const worldgen::GeneratorParams& gp = g.params();
    if (c.y < gp.hellStart + 16)
        return std::nullopt;
    const worldgen::Stratum st = g.stratumAt(c.y);
    if (st != worldgen::Stratum::Stone && st != worldgen::Stratum::Deep)
        return std::nullopt;
    if (c.y + 5 > g.surfaceHeight(c.x, c.z) - prm.dungeonCover)
        return std::nullopt;

    const bool deep = st == worldgen::Stratum::Deep;
    Plan p;
    p.info.kind = StructureKind::Dungeon;
    p.info.origin = c;
    const Mat wall = deep ? im.deepWall : im.cobble;
    // Shell over rock only, so caves that cross it stay open (the way in).
    p.add(c + ivec3(-hx - 1, 0, -hz - 1), c + ivec3(hx + 1, 5, hz + 1), wall, Mode::Solid);
    p.add(c + ivec3(-hx, 0, -hz), c + ivec3(hx, 0, hz), wall);         // floor, even over a cave
    p.add(c + ivec3(-hx, 1, -hz), c + ivec3(hx, 4, hz), im.air);       // the room
    const BlockId spawner = deep && rng.chance(0.7f) ? im.spawnerBoneKnight : im.spawnerGloomling;
    if (spawner != kInvalidBlock) {
        p.place(c + ivec3(0, 1, 0), Mat{spawner});
        p.info.spawners.push_back(c + ivec3(0, 1, 0));
    }
    if (im.chest.a != kInvalidBlock) {
        const u32 chests = rng.chance(0.5f) ? 2u : 1u;
        for (u32 i = 0; i < chests; ++i) {
            // Against a wall, away from the corners.
            const i32 side = rng.range(0, 3);
            ivec3 at = c + ivec3(0, 1, 0);
            if (side < 2) {
                at.x += side == 0 ? -hx : hx;
                at.z += rng.range(-hz + 1, hz - 1);
            } else {
                at.z += side == 2 ? -hz : hz;
                at.x += rng.range(-hx + 1, hx - 1);
            }
            if (std::any_of(p.info.chests.begin(), p.info.chests.end(),
                            [&](const sim::GeneratedChest& x) { return x.voxel == at; }))
                continue;
            p.place(at, im.chest);
            p.info.chests.push_back({at, deep ? "deep_dungeon_chest" : "dungeon_chest"});
        }
    }
    return p;
}

// ---- mineshafts --------------------------------------------------------------

std::optional<Plan> planMineshaft(const Impl& im, const StructureParams& prm, const worldgen::Generator& g,
                                  ivec2 cell) {
    Rng rng{g.hashAt(ivec3(cell.x, 0, cell.y), kSaltMineshaft)};
    if (!rng.chance(prm.mineshaftChance))
        return std::nullopt;
    const i32 M = prm.mineshaftCell, reach = prm.mineshaftReach;
    const i32 margin = reach + 6;
    if (M < 2 * margin + 2)
        return std::nullopt;
    ivec3 hub(cell.x * M + rng.range(margin, M - margin - 1), 0, cell.y * M + rng.range(margin, M - margin - 1));
    const worldgen::GeneratorParams& gp = g.params();
    hub.y = std::min(g.surfaceHeight(hub.x, hub.z) - prm.mineshaftCover, gp.seaLevel - 40) - rng.range(0, 30);
    if (g.stratumAt(hub.y) != worldgen::Stratum::Stone || hub.y < gp.deepStart + 8)
        return std::nullopt;

    Plan p;
    p.info.kind = StructureKind::Mineshaft;
    p.info.origin = hub;
    // Hub: a dirt-floored room, 11 x 11 and 5 high.
    p.add(hub + ivec3(-5, 0, -5), hub + ivec3(5, 0, 5), im.dirt);
    p.add(hub + ivec3(-5, 1, -5), hub + ivec3(5, 5, 5), im.air);

    struct Head {
        ivec3 at; // corridor floor at its first voxel
        u32 dir;
        u32 depth;
    };
    std::vector<Head> open;
    for (u32 d = 0; d < 4; ++d)
        open.push_back({hub + kDirs[d] * 6, d, 0});
    u32 segments = 0;
    bool spawnerPlaced = !rng.chance(0.6f) || im.spawnerGloomling == kInvalidBlock;
    usize next = 0;
    while (next < open.size() && segments < prm.mineshaftSegments) {
        const Head h = open[next++];
        const ivec3 d = kDirs[h.dir], lat = lateralOf(d);
        i32 len = 8 + 4 * rng.range(0, 4);
        // Stay within reach of the hub.
        for (; len > 4; len -= 4) {
            const ivec3 end = h.at + d * (len - 1);
            if (std::abs(end.x - hub.x) <= reach && std::abs(end.z - hub.z) <= reach)
                break;
        }
        const ivec3 end = h.at + d * (len - 1);
        if (std::abs(end.x - hub.x) > reach || std::abs(end.z - hub.z) > reach)
            continue;
        ++segments;
        // Plank floor where the corridor crosses a cave, then the corridor itself.
        p.add(h.at - lat, end + lat, im.plank, Mode::Air);
        p.add(h.at - lat + ivec3(0, 1, 0), end + lat + ivec3(0, 3, 0), im.air);
        // Timber frames every 4 m: fence posts on both sides, a plank beam over them.
        for (i32 s = 2; s < len; s += 4) {
            const ivec3 f = h.at + d * s;
            p.add(f - lat + ivec3(0, 1, 0), f - lat + ivec3(0, 2, 0), im.fence);
            p.add(f + lat + ivec3(0, 1, 0), f + lat + ivec3(0, 2, 0), im.fence);
            p.add(f - lat + ivec3(0, 3, 0), f + lat + ivec3(0, 3, 0), im.plank);
        }
        // A chest in an alcove in the wall now and then.
        if (im.chest.a != kInvalidBlock && rng.chance(0.25f)) {
            const i32 s = 4 * rng.range(0, (len - 1) / 4); // between frames
            const ivec3 at = h.at + d * s + lat * (rng.chance(0.5f) ? 2 : -2) + ivec3(0, 1, 0);
            p.place(at, im.chest);
            p.info.chests.push_back({at, "mineshaft_chest"});
        }
        if (!spawnerPlaced && h.depth >= 1 && rng.chance(0.3f)) {
            const ivec3 at = h.at + d * (len / 2 - 1 + (len / 2) % 2) + ivec3(0, 1, 0);
            p.place(at, Mat{im.spawnerGloomling});
            p.info.spawners.push_back(at);
            spawnerPlaced = true;
        }
        if (h.depth >= 5)
            continue;
        const ivec3 tip = end + d;
        if (rng.chance(0.3f)) {
            // Crossing: a 5 x 5 room, 4 high, with exits ahead and to both sides.
            const ivec3 cc = tip + d * 2;
            p.add(cc + ivec3(-2, 0, -2), cc + ivec3(2, 0, 2), im.plank, Mode::Air);
            p.add(cc + ivec3(-2, 1, -2), cc + ivec3(2, 4, 2), im.air);
            for (u32 turn : {0u, 1u, 3u}) {
                const u32 nd = (h.dir + turn) % 4;
                if (rng.chance(0.75f))
                    open.push_back({cc + kDirs[nd] * 3, nd, h.depth + 1});
            }
        } else {
            const i32 r = rng.range(0, 99);
            if (r < 55)
                open.push_back({tip, h.dir, h.depth + 1});
            else if (r < 75)
                open.push_back({tip - d * 2 + lat * 2, (h.dir + 1) % 4, h.depth + 1});
            else if (r < 95)
                open.push_back({tip - d * 2 - lat * 2, (h.dir + 3) % 4, h.depth + 1});
            // else: a dead end
        }
    }
    return p;
}

// ---- ruins -------------------------------------------------------------------

bool nearTown(const Impl& im, const StructureParams& prm, const worldgen::Generator& g, ivec3 c, i32 size) {
    if (!im.towns)
        return false;
    for (const TownInfo& t : im.towns->townsNear(g, ivec2(c.x, c.z), 1024)) {
        const i32 keep = t.radius + t.blend + prm.ruinTownMargin + size;
        const i32 dx = t.centre.x - c.x, dz = t.centre.z - c.z;
        if (dx * dx + dz * dz < keep * keep)
            return true;
    }
    return false;
}

std::optional<Plan> planRuin(const Impl& im, const StructureParams& prm, const worldgen::Generator& g, ivec2 cell) {
    Rng rng{g.hashAt(ivec3(cell.x, 1, cell.y), kSaltRuin)};
    if (!rng.chance(prm.ruinChance))
        return std::nullopt;
    const i32 R = prm.ruinCell;
    const i32 hx = rng.range(3, 5), hz = rng.range(3, 5);
    ivec3 c(cell.x * R + rng.range(24, R - 25), 0, cell.y * R + rng.range(24, R - 25));
    const worldgen::GeneratorParams& gp = g.params();
    // Dry, gentle ground away from water and towns.
    i32 lo = 1 << 20, hi = -(1 << 20);
    for (i32 dz : {-hz - 1, 0, hz + 1})
        for (i32 dx : {-hx - 1, 0, hx + 1}) {
            const i32 h = g.surfaceHeight(c.x + dx, c.z + dz);
            lo = std::min(lo, h);
            hi = std::max(hi, h);
        }
    if (lo <= gp.seaLevel + 1 || hi - lo > 4)
        return std::nullopt;
    if (g.nearWaterFeature(c.x, c.z, std::max(hx, hz) + 8))
        return std::nullopt;
    if (nearTown(im, prm, g, c, std::max(hx, hz) + 2))
        return std::nullopt;
    c.y = g.surfaceHeight(c.x, c.z);
    const worldgen::Biome biome = g.biomeAt(c.x, c.z, c.y);
    const bool desert = biome == worldgen::Biome::Desert || biome == worldgen::Biome::Badlands;
    const Mat wall = desert ? im.desertWall : im.ruinWall;

    Plan p;
    p.info.kind = StructureKind::Ruin;
    p.info.origin = c;
    const u32 door = static_cast<u32>(rng.range(0, 3));
    for (i32 z = -hz; z <= hz; ++z)
        for (i32 x = -hx; x <= hx; ++x) {
            const i32 gy = g.surfaceHeight(c.x + x, c.z + z);
            const ivec3 col(c.x + x, gy, c.z + z);
            const bool edge = std::abs(x) == hx || std::abs(z) == hz;
            if (!edge) {
                // A worn floor of cobble and gravel, open to the sky.
                p.set(col, im.floorMix);
                p.add(col + ivec3(0, 1, 0), col + ivec3(0, 5, 0), im.air);
                continue;
            }
            const bool corner = std::abs(x) == hx && std::abs(z) == hz;
            // Doorway in the middle of one side.
            const bool doorway = (door == 0 && x == -hx && std::abs(z) <= 0) ||
                                 (door == 1 && x == hx && std::abs(z) <= 0) ||
                                 (door == 2 && z == -hz && std::abs(x) <= 0) ||
                                 (door == 3 && z == hz && std::abs(x) <= 0);
            // Crumbled walls: corners stand tallest.
            i32 h = corner ? rng.range(2, 4) : rng.range(0, 3);
            if (doorway)
                h = 0;
            p.add(col - ivec3(0, 2, 0), col, wall, Mode::Air); // footing over dips
            p.set(col, wall);
            if (h > 0)
                p.add(col + ivec3(0, 1, 0), col + ivec3(0, h, 0), wall);
            if (h < 5)
                p.add(col + ivec3(0, h + 1, 0), col + ivec3(0, 5, 0), im.air);
        }
    const bool cellar = rng.chance(0.5f) && im.ladder[2] != kInvalidBlock;
    if (im.chest.a != kInvalidBlock) {
        const ivec3 at(c.x + (rng.chance(0.5f) ? hx - 1 : -hx + 1), 0, c.z + (rng.chance(0.5f) ? hz - 1 : -hz + 1));
        const ivec3 chestAt(at.x, g.surfaceHeight(at.x, at.z) + 1, at.z);
        p.place(chestAt, im.chest);
        p.info.chests.push_back({chestAt, "ruin_chest"});
    }
    if (cellar) {
        // A 5 x 5 cellar, 3 high, below the floor, reached down a ladder on its north wall.
        const i32 top = lo - 3; // cellar ceiling
        const ivec3 f(c.x, top - 4, c.z); // cellar floor centre
        p.add(f + ivec3(-3, 0, -3), f + ivec3(3, 4, 3), wall);
        p.add(f + ivec3(-2, 1, -2), f + ivec3(2, 3, 2), im.air);
        const ivec3 shaft(c.x, 0, c.z - 1);
        const i32 floorY = g.surfaceHeight(shaft.x, shaft.z);
        p.add(ivec3(shaft.x, f.y + 1, shaft.z - 1), ivec3(shaft.x, floorY, shaft.z - 1), wall); // ladder's wall
        p.add(ivec3(shaft.x, f.y + 1, shaft.z), ivec3(shaft.x, floorY + 1, shaft.z), Mat{im.ladder[2]});
        const ivec3 lootAt = f + ivec3(rng.chance(0.5f) ? 2 : -2, 1, 2);
        if (im.chest.a != kInvalidBlock) {
            p.place(lootAt, im.chest);
            p.info.chests.push_back({lootAt, "ruin_cellar_chest"});
        }
        if (im.spawnerGloomling != kInvalidBlock && rng.chance(0.3f)) {
            const ivec3 at = f + ivec3(0, 1, 1);
            p.place(at, Mat{im.spawnerGloomling});
            p.info.spawners.push_back(at);
        }
    }
    return p;
}

// ---- catacombs ---------------------------------------------------------------

std::optional<Plan> planCatacomb(const Impl& im, const worldgen::Generator& g, const TownInfo& t) {
    const ivec3 axis = t.cryptGate - t.cellarEntrance;
    if (axis == ivec3(0))
        return std::nullopt;
    const ivec3 d = std::abs(axis.x) > std::abs(axis.z) ? ivec3(axis.x > 0 ? 1 : -1, 0, 0)
                                                         : ivec3(0, 0, axis.z > 0 ? 1 : -1);
    const ivec3 lat = lateralOf(d);
    const ivec3 gate = t.cryptGate;
    Rng rng{g.hashAt(gate, kSaltCatacomb)};
    Plan p;
    p.info.kind = StructureKind::Catacomb;
    p.info.origin = gate;
    // Corridor on from the gate: 3 wide, 3 high, crypt walls with bones in them.
    // Straight ahead the hall would sit under the town's plaza, where players
    // spawn and dig straight down (playtest 2026-12-15: the shaft from spawn
    // fell into the hall beside its spawner). So when the straight hall would
    // come within kPlazaClear metres of the town centre, the corridor turns
    // left or right after a few metres and the hall lies off to the side.
    constexpr i32 kPlazaClear = 24;
    const i32 len = 10;
    auto flatDist = [&](ivec3 a) { return glm::length(vec2(static_cast<f32>(a.x - t.centre.x), static_cast<f32>(a.z - t.centre.z))); };
    ivec3 turnAt = gate + d * len, dir = d; // where the corridor ends (or turns) and which way the hall lies
    i32 legLen = 0;
    if (flatDist(gate + d * (len + 5)) < static_cast<f32>(kPlazaClear)) {
        const i32 side = ((g.hashAt(gate, kSaltCatacomb) >> 61) & 1u) != 0 ? 1 : -1;
        turnAt = gate + d * 5;
        dir = lat * side;
        legLen = 16;
    }
    const ivec3 c0 = gate + d, c1 = turnAt;
    const ivec3 l0 = turnAt + dir, l1 = turnAt + dir * legLen;
    const ivec3 dirLat = lateralOf(dir);
    p.add(c0 - lat * 2 + ivec3(0, -2, 0), c1 + lat * 2 + ivec3(0, 2, 0), im.crypt);
    if (legLen > 0) {
        p.add(l0 - dirLat * 2 + ivec3(0, -2, 0), l1 + dirLat * 2 + ivec3(0, 2, 0), im.crypt);
        p.add(c1 - lat * 2 + ivec3(0, -2, 0), c1 + d * 2 + lat * 2 + ivec3(0, 2, 0), im.crypt); // the elbow's outer wall
    }
    p.add(c0 - lat + ivec3(0, -2, 0), c1 + lat + ivec3(0, -2, 0), im.cryptFloor);
    if (legLen > 0)
        p.add(l0 - dirLat + ivec3(0, -2, 0), l1 + dirLat + ivec3(0, -2, 0), im.cryptFloor);
    p.add(c0 - lat + ivec3(0, -1, 0), c1 + lat + ivec3(0, 1, 0), im.air);
    if (legLen > 0)
        p.add(l0 - dirLat + ivec3(0, -1, 0), l1 + dirLat + ivec3(0, 1, 0), im.air);
    const ivec3 hallDoor = legLen > 0 ? l1 : c1; // last corridor cell: the hall's wall goes through it
    // Burial hall: 9 x 9, 4 high, with a bone knight spawner in the middle.
    const ivec3 hc = hallDoor + dir * 5;
    p.add(hc + ivec3(-5, -2, -5), hc + ivec3(5, 3, 5), im.crypt);
    p.add(hc + ivec3(-4, -2, -4), hc + ivec3(4, -2, 4), im.cryptFloor);
    p.add(hc + ivec3(-4, -1, -4), hc + ivec3(4, 2, 4), im.air);
    // The doorway from the corridor through the hall's wall (it used to be walled up).
    const ivec3 doorLat = lateralOf(dir);
    p.add(hallDoor - doorLat + ivec3(0, -1, 0), hallDoor + doorLat + ivec3(0, 1, 0), im.air);
    for (i32 sx : {-2, 2}) // pillars
        for (i32 sz : {-2, 2})
            p.add(hc + ivec3(sx, -1, sz), hc + ivec3(sx, 2, sz), im.crypt);
    if (im.spawnerBoneKnight != kInvalidBlock) {
        p.place(hc + ivec3(0, -1, 0), Mat{im.spawnerBoneKnight});
        p.info.spawners.push_back(hc + ivec3(0, -1, 0));
    }
    if (im.chest.a != kInvalidBlock) {
        // Two chests at the far end, in the corners beside the back wall.
        for (i32 side : {-1, 1}) {
            const ivec3 at = hc + dir * 4 + doorLat * (3 * side) + ivec3(0, -1, 0);
            if (side > 0 && !rng.chance(0.6f))
                continue;
            p.place(at, im.chest);
            p.info.chests.push_back({at, "crypt_chest"});
        }
    }
    return p;
}


// ---- shipwrecks --------------------------------------------------------------

// A ship is drawn in its own frame: u runs along the keel (bow at -half,
// stern at +half), v across it, y up from the keel. Hull half-width by
// height over the keel: a narrow keel, a round bilge, straight sides.
constexpr i32 kHullProfile[6] = {1, 2, 3, 3, 3, 3};

// world::Facing index (North -Z, East +X, South +Z, West -X) of a horizontal direction.
u32 facingIndex(ivec3 dir) {
    if (dir.z < 0)
        return 0;
    if (dir.x > 0)
        return 1;
    if (dir.z > 0)
        return 2;
    return 3;
}

std::optional<Plan> planShipwreck(const Impl& im, const StructureParams& prm, const worldgen::Generator& g,
                                  ivec2 cell) {
    if (im.water.a == kInvalidBlock)
        return std::nullopt;
    Rng rng{g.hashAt(ivec3(cell.x, 2, cell.y), kSaltShipwreck)};
    if (!rng.chance(prm.shipwreckChance))
        return std::nullopt;
    const i32 W = prm.shipwreckCell;
    const i32 sea = g.params().seaLevel;
    const i32 half = rng.range(9, 12);
    const u32 dirIdx = static_cast<u32>(rng.range(0, 3));
    const ivec3 d = kDirs[dirIdx], lat = lateralOf(d);
    // A few tries inside the cell for a stretch of flat, deep enough sea floor.
    ivec3 o(0);
    bool found = false;
    for (u32 attempt = 0; attempt < 4 && !found; ++attempt) {
        const i32 margin = half + 8;
        const ivec3 c(cell.x * W + rng.range(margin, W - margin - 1), 0, cell.y * W + rng.range(margin, W - margin - 1));
        i32 lo = 1 << 20, hi = -(1 << 20);
        for (i32 u = -half; u <= half; u += 3)
            for (i32 v : {-3, 0, 3}) {
                const ivec3 at = c + d * u + lat * v;
                const i32 h = g.surfaceHeight(at.x, at.z);
                lo = std::min(lo, h);
                hi = std::max(hi, h);
            }
        if (hi > sea - prm.shipwreckMinDepth || hi - lo > 4)
            continue;
        if (g.biomeAt(c.x, c.z, g.surfaceHeight(c.x, c.z)) != worldgen::Biome::Ocean)
            continue;
        if (g.nearWaterFeature(c.x, c.z, half + 4))
            continue;
        if (nearTown(im, prm, g, c, half + 4)) // towns reshape their ground, sea floor included
            continue;
        o = ivec3(c.x, lo - 1, c.z); // the keel settles a metre into the sand
        found = true;
    }
    if (!found)
        return std::nullopt;

    // Room for a stern cabin under the waves? Everything that holds water
    // stays below the sea's surface (only the mast may break it).
    const i32 headroom = sea - o.y;     // metres of water above the keel
    const bool cabin = headroom >= 11;  // the cabin roof's railing stays under too
    const i32 waterTop = std::min(headroom, cabin ? 10 : 6);
    const bool broken = rng.chance(0.35f);
    const bool mastFallen = rng.chance(0.3f);

    Plan p;
    p.info.kind = StructureKind::Shipwreck;
    p.info.origin = o;
    auto at = [&](i32 u, i32 v, i32 y) { return o + d * u + lat * v + ivec3(0, y, 0); };
    auto box = [&](i32 u0, i32 v0, i32 y0, i32 u1, i32 v1, i32 y1, const Mat& m, Mode mode = Mode::Set) {
        if (&m == &im.water) // water never above the sea
            y1 = std::min(y1, waterTop);
        if (y0 <= y1)
            p.add(at(u0, v0, y0), at(u1, v1, y1), m, mode);
    };
    auto put = [&](i32 u, i32 v, i32 y, BlockId b) {
        if (b != kInvalidBlock)
            p.set(at(u, v, y), Mat{b});
    };
    // A door standing open in the doorway (u, v), hinged on the wall at +lat.
    // Placed last, like the chests, so nothing carves it away.
    auto door = [&](i32 u, i32 v, i32 y) {
        const u32 f = facingIndex(-lat);
        if (im.shipDoor[f] == kInvalidBlock || im.shipDoorTop[f] == kInvalidBlock)
            return;
        p.place(at(u, v, y), Mat{im.shipDoor[f]});
        p.place(at(u, v, y + 1), Mat{im.shipDoorTop[f]});
    };
    // Half-width of the hull at slice u and height y: the bow comes to a
    // point, the stern is a flat transom a little narrower than the beam.
    auto halfWidth = [&](i32 u, i32 y) {
        const i32 bow = (u + half) / 2 + (y >= 4 ? 1 : 0); // the bow flares at the deck
        const i32 stern = u == half ? 2 : 3;
        return std::min({kHullProfile[std::min(y, 5)], bow, stern});
    };

    // Sea floor out of the way above the keel, then the hull slice by slice.
    box(-half - 3, -4, 1, half + 1, 4, 9, im.water);
    for (i32 u = -half; u <= half; ++u)
        for (i32 y = 0; y <= 5; ++y) {
            const i32 w = halfWidth(u, y);
            if (y == 0 || y == 4 || u == -half || u == half) {
                // Keel, deck and the two ends: whole rows (the deck has holes).
                box(u, -w, y, u, w, y, y == 4 ? im.deck : im.hull);
                if (y == 5 && w >= 1)
                    box(u, -w + 1, y, u, w - 1, y, im.water); // open above the transom
                continue;
            }
            // The gunwale (y 5) is a fence rail with gaps; below it, planks.
            const Mat& side = y == 5 ? im.rail : im.hull;
            box(u, -w, y, u, -w, y, side);
            box(u, w, y, u, w, y, side);
            if (w >= 1)
                box(u, -w + 1, y, u, w - 1, y, im.water);
        }
    // The bowsprit: a spar out over the bow, tilted up.
    box(-half - 1, 0, 5, -half - 1, 0, 5, im.mast);
    box(-half - 3, 0, 6, -half - 2, 0, 6, im.mast);
    // A hatch into the hold, forward of the mast.
    const i32 hatch = -half / 2;
    box(hatch, -1, 4, hatch + 1, 1, 4, im.water);

    // ---- the hold ----
    // Forward: the cargo hold, barrels stacked along both sides.
    for (i32 u = -half + 3; u <= -half + 7; ++u)
        for (i32 v : {-1, 1}) {
            if (rng.chance(0.55f))
                put(u, v, 1, im.barrel);
            if (rng.chance(0.3f))
                put(u, v * 2, 2, im.barrel);
        }
    // Aft: a plank bulkhead with a door into the crew's quarters, bunks
    // along one side, a carpet down the middle and a lantern.
    const i32 bulk = 3;
    box(bulk, -2, 1, bulk, 2, 3, im.hull);
    box(bulk, 0, 1, bulk, 0, 2, im.water); // the doorway
    door(bulk, 0, 1);
    const i32 aftEnd = half - 1;
    for (i32 u = bulk + 2; u <= std::min(bulk + 3, aftEnd - 1); ++u)
        put(u, 1, 1, im.bed);
    for (i32 u = bulk + 1; u <= aftEnd - 1; ++u)
        put(u, 0, 1, im.carpet);
    put(aftEnd, -1, 1, im.barrel);
    put(bulk + 1, -1, 1, im.lantern);

    const i32 mastU = broken ? -4 : -1;
    // A couple of barrels lashed on deck, by the mast.
    if (rng.chance(0.6f))
        put(mastU + 2, 2, 5, im.barrel);
    if (rng.chance(0.4f))
        put(mastU + 3, -2, 5, im.barrel);

    if (cabin) {
        // Stern cabin: 5 long, 5 wide, 3 high, its door facing the bow. A
        // quarterdeck on its roof with a rail and the ship's bell.
        const i32 c0 = half - 5, c1 = half - 1;
        box(c0, -2, 5, c1, 2, 7, im.cabinWall);
        box(c0 + 1, -1, 5, c1 - 1, 1, 7, im.water);
        box(c0, 0, 5, c0, 0, 6, im.water); // the doorway
        door(c0, 0, 5);
        box(c0, -2, 8, c1, 2, 8, im.deck); // roof, holed like the deck
        for (i32 u = c0; u <= c1; ++u)
            for (i32 v = -2; v <= 2; ++v)
                if (u == c0 || u == c1 || std::abs(v) == 2)
                    box(u, v, 9, u, v, 9, im.rail);
        put(c0 + 2, 0, 9, im.bell);
        // Inside: the captain's bunk, chart table and chest on one side, a
        // bookshelf and the navigator's corner on the other, a carpet
        // between, a lantern by the door and a painting of the sea on the
        // back wall.
        put(c0 + 1, 1, 5, im.bed);
        put(c0 + 2, 1, 5, im.chartTable);
        put(c0 + 2, -1, 5, im.bookshelf);
        put(c0 + 2, -1, 6, im.bookshelf);
        put(c0 + 1, -1, 5, im.lantern);
        for (i32 u = c0 + 1; u <= c1 - 1; ++u)
            put(u, 0, 5, im.carpet);
        put(c1 - 1, 0, 6, im.painting[facingIndex(-d)]); // on the stern wall, facing the bow
    }
    // The mast: standing (with a torn sail when it is tall enough), or broken
    // off and lying across the sea floor beside the hull.
    const i32 mastH = rng.range(6, 11);
    if (mastFallen) {
        box(mastU, 0, 5, mastU, 0, 6, im.mast);
        const i32 side = rng.chance(0.5f) ? 1 : -1;
        const i32 from = side * 4, to = side * (3 + mastH);
        box(mastU + 1, std::min(from, to), 1, mastU + 1, std::max(from, to), 1, im.mast);
    } else {
        box(mastU, 0, 1, mastU, 0, 4 + mastH, im.mast);
        if (mastH >= 8) {
            box(mastU, -3, 3 + mastH, mastU, 3, 3 + mastH, im.mast); // the yard
            box(mastU + 1, -2, 7, mastU + 1, 2, std::min(2 + mastH, waterTop), im.sail);
        }
    }
    // Broken in two: a gap amidships, aft of the mast and forward of the bulkhead.
    if (broken) {
        const i32 gap = rng.range(-1, 0);
        box(gap, -4, 0, gap + 1, 4, 9, im.water);
    }
    // Cargo that spilled when she went down: barrels on the sea floor nearby.
    if (im.barrel != kInvalidBlock) {
        const i32 spilled = rng.range(1, 4);
        for (i32 i = 0; i < spilled; ++i) {
            const i32 side = rng.chance(0.5f) ? 1 : -1;
            const ivec3 b = at(rng.range(-half + 2, half - 2), side * rng.range(5, 7), 0);
            const i32 floor = g.surfaceHeight(b.x, b.z);
            if (floor + 1 < sea)
                p.set(ivec3(b.x, floor + 1, b.z), Mat{im.barrel});
        }
    }

    if (im.chest.a != kInvalidBlock) {
        // Supply chest in the cargo hold, among the barrels.
        const i32 su = -half + 5;
        const i32 sv = rng.chance(0.5f) ? 1 : -1;
        p.place(at(su, sv, 1), im.chest);
        p.info.chests.push_back({at(su, sv, 1), "shipwreck_supply_chest"});
        if (cabin) {
            const i32 cu = half - 2;
            p.place(at(cu, 1, 5), im.chest);
            p.info.chests.push_back({at(cu, 1, 5), "shipwreck_treasure_chest"});
            if (rng.chance(0.5f)) {
                p.place(at(cu, -1, 5), im.chest);
                p.info.chests.push_back({at(cu, -1, 5), "shipwreck_map_chest"});
            }
        } else {
            // No cabin: the captain's chest went down in the crew's quarters.
            const i32 cu = half - 2;
            p.place(at(cu, -1, 1), im.chest);
            p.info.chests.push_back({at(cu, -1, 1), "shipwreck_treasure_chest"});
        }
    }
    return p;
}

} // namespace

// ---- pass --------------------------------------------------------------------

StructurePass::StructurePass(const world::BlockRegistry& registry, std::shared_ptr<const TownPass> towns,
                             const StructureParams& params)
    : m_params(params), m_impl(std::make_unique<Impl>()) {
    Impl& im = *m_impl;
    im.registry = &registry;
    im.towns = std::move(towns);
    const BlockId stone = im.find("stone", world::kAir);
    const BlockId cobble = im.find("cobblestone", stone);
    const BlockId mossy = im.find("mossy_cobblestone", cobble);
    const BlockId bricks = im.find("stone_bricks", cobble);
    const BlockId mossyBricks = im.find("mossy_stone_bricks", bricks);
    const BlockId cracked = im.find("cracked_stone_bricks", bricks);
    im.air = Mat{world::kAir};
    im.cobble = Mat{cobble, mossy, 35};
    im.deepWall = Mat{bricks, cracked, 30, mossyBricks, 15};
    im.crypt = Mat{mossyBricks, bricks, 30, im.find("bone", mossyBricks), 8};
    im.cryptFloor = Mat{im.find("flagstones", cracked), cracked, 30};
    im.ruinWall = Mat{bricks, mossyBricks, 35, cracked, 20};
    const BlockId sandstone = im.find("sandstone", bricks);
    im.desertWall = Mat{sandstone, im.find("cut_sandstone", sandstone), 0, im.find("smooth_sandstone", sandstone), 0};
    im.floorMix = Mat{cobble, im.find("gravel", cobble), 30, mossy, 25};
    const BlockId planks = im.find("oak_planks", cobble);
    im.plank = Mat{planks};
    im.fence = Mat{im.find("oak_fence", planks)};
    im.dirt = Mat{im.find("dirt", stone)};
    im.chest = Mat{im.find("chest")};
    // Shipwrecks: weathered oak and pine, rotted through here and there.
    const BlockId water = im.find("water");
    const BlockId pine = im.find("pine_planks", planks);
    im.water = Mat{water};
    im.hull = Mat{planks, pine, 30, water, 7};
    im.deck = Mat{planks, pine, 25, water, 14};
    im.cabinWall = Mat{pine, planks, 30, water, 10};
    im.mast = Mat{im.find("pine_log", im.find("oak_log", planks))};
    im.sail = Mat{im.find("cloth_white", planks), water, 35};
    im.rail = Mat{im.find("oak_fence", planks), water, 30};
    im.barrel = im.find("barrel");
    im.lantern = im.find("lantern");
    im.bed = im.find("bed_white");
    im.carpet = im.find("carpet_red");
    im.bookshelf = im.find("bookshelf");
    im.chartTable = im.find("cartography_table");
    im.bell = im.find("bell");
    static constexpr const char* kFacingSuffix[4] = {"", "_east", "_south", "_west"};
    for (u32 f = 0; f < 4; ++f) {
        // Wreck doors hang open: the open oak door whose panel lies like a ladder facing f
        // (opening turns a door's panel a quarter turn on from its closed facing).
        const char* closed = kFacingSuffix[(f + 3) % 4];
        im.shipDoor[f] = im.find(std::string("oak_door_open") + closed);
        im.shipDoorTop[f] = im.find(std::string("oak_door_open_top") + closed);
        im.painting[f] = im.find(std::string("painting_sea") + kFacingSuffix[f]);
    }
    im.spawnerGloomling = im.find("spawner_gloomling");
    im.spawnerBoneKnight = im.find("spawner_bone_knight");
    static constexpr const char* kLadder[4] = {"ladder", "ladder_east", "ladder_south", "ladder_west"};
    for (u32 i = 0; i < 4; ++i)
        im.ladder[i] = im.find(kLadder[i]);
}

StructurePass::~StructurePass() = default;

std::vector<StructureInfo> StructurePass::structuresIn(const worldgen::Generator& g, ivec3 lo, ivec3 hi) const {
    std::vector<Plan> plans;
    plansIn(g, lo, hi, plans);
    std::vector<StructureInfo> out;
    out.reserve(plans.size());
    for (Plan& p : plans)
        out.push_back(std::move(p.info));
    return out;
}

void StructurePass::plansIn(const worldgen::Generator& g, ivec3 lo, ivec3 hi, std::vector<Plan>& out) const {
    const Impl& im = *m_impl;
    const StructureParams& prm = m_params;
    const worldgen::GeneratorParams& gp = g.params();
    const i32 top = g.maxSurfaceHeight();
    auto keep = [&](std::optional<Plan>&& p) {
        if (p && overlaps(p->info.lo, p->info.hi, lo, hi))
            out.push_back(std::move(*p));
    };

    // Dungeons sit inside their cell, so only the cells the box touches matter.
    if (hi.y >= gp.hellStart && lo.y <= top - prm.dungeonCover) {
        const i32 S = prm.dungeonCell, V = prm.dungeonLayer;
        const i32 y0 = std::max(floorDiv(lo.y, V), floorDiv(gp.hellStart, V));
        const i32 y1 = std::min(floorDiv(hi.y, V), floorDiv(top, V));
        for (i32 cy = y0; cy <= y1; ++cy)
            for (i32 cz = floorDiv(lo.z, S); cz <= floorDiv(hi.z, S); ++cz)
                for (i32 cx = floorDiv(lo.x, S); cx <= floorDiv(hi.x, S); ++cx)
                    keep(planDungeon(im, prm, g, ivec3(cx, cy, cz)));
    }
    // Mineshafts: in the stone stratum, inside their cell.
    if (hi.y >= gp.deepStart && lo.y <= std::min(top - prm.mineshaftCover, gp.seaLevel - 40)) {
        const i32 M = prm.mineshaftCell;
        for (i32 cz = floorDiv(lo.z, M); cz <= floorDiv(hi.z, M); ++cz)
            for (i32 cx = floorDiv(lo.x, M); cx <= floorDiv(hi.x, M); ++cx)
                keep(planMineshaft(im, prm, g, ivec2(cx, cz)));
    }
    // Ruins: on dry ground, cellars reach ~12 m down.
    if (hi.y >= gp.seaLevel - 16 && lo.y <= top + 8) {
        const i32 R = prm.ruinCell;
        for (i32 cz = floorDiv(lo.z, R); cz <= floorDiv(hi.z, R); ++cz)
            for (i32 cx = floorDiv(lo.x, R); cx <= floorDiv(hi.x, R); ++cx)
                keep(planRuin(im, prm, g, ivec2(cx, cz)));
    }
    // Catacombs behind the crypt gates (crypts are ~12 m under a plaza).
    if (prm.catacombs && im.towns && hi.y >= gp.seaLevel - 32 && lo.y <= top) {
        const ivec2 mid((lo.x + hi.x) / 2, (lo.z + hi.z) / 2);
        const i32 half = std::max(hi.x - lo.x, hi.z - lo.z) / 2 + 1;
        for (const TownInfo& t : im.towns->townsNear(g, mid, half + 256))
            if (t.cryptGate != ivec3(0) || t.cellarEntrance != ivec3(0))
                keep(planCatacomb(im, g, t));
    }
    // Shipwrecks on the sea floor (the mast can reach a little above the waves).
    if (hi.y >= gp.seaLevel - gp.surfaceAmplitude - 48 && lo.y <= gp.seaLevel + 8) {
        const i32 C = prm.shipwreckCell;
        for (i32 cz = floorDiv(lo.z, C); cz <= floorDiv(hi.z, C); ++cz)
            for (i32 cx = floorDiv(lo.x, C); cx <= floorDiv(hi.x, C); ++cx)
                keep(planShipwreck(im, prm, g, ivec2(cx, cz)));
    }
}

void StructurePass::apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const ivec3 o = coord.origin();
    const ivec3 clo = o, chi = o + ivec3(world::kChunkSize - 1);
    std::vector<Plan> plans;
    plansIn(g, clo, chi, plans);
    const Impl& im = *m_impl;
    const u64 seed = g.hashAt(ivec3(0), kSaltVoxel);
    // Every structure's blocks first, then every chest and spawner on top.
    for (bool lastPass : {false, true})
        for (const Plan& p : plans)
            for (const Op& op : lastPass ? p.last : p.ops) {
                if (!overlaps(op.lo, op.hi, clo, chi))
                    continue;
                const ivec3 a = glm::max(op.lo, clo), b = glm::min(op.hi, chi);
                for (i32 y = a.y; y <= b.y; ++y)
                    for (i32 z = a.z; z <= b.z; ++z)
                        for (i32 x = a.x; x <= b.x; ++x) {
                            const ivec3 local = ivec3(x, y, z) - o;
                            if (op.mode != Mode::Set) {
                                const BlockId was = chunk.get(local);
                                if (op.mode == Mode::Solid ? was == world::kAir : im.solid(was))
                                    continue;
                            }
                            const BlockId to = op.mat.b == kInvalidBlock && op.mat.c == kInvalidBlock
                                                   ? op.mat.a
                                                   : op.mat.pick(hashCombine(seed, hashIvec3(x, y, z)));
                            chunk.set(local, to);
                        }
            }
}

void StructurePass::chestsInChunk(const worldgen::Generator& g, world::ChunkCoord coord,
                                  std::vector<sim::GeneratedChest>& out) const {
    const ivec3 o = coord.origin();
    std::vector<Plan> plans;
    plansIn(g, o, o + ivec3(world::kChunkSize - 1), plans);
    for (const Plan& p : plans)
        for (const sim::GeneratedChest& c : p.info.chests)
            if (world::chunkOf(c.voxel) == coord)
                out.push_back(c);
}

std::vector<ivec3> StructurePass::ruinDiscs(const worldgen::Generator& g, ivec2 lo, ivec2 hi) const {
    std::vector<ivec3> discs;
    const i32 R = m_params.ruinCell;
    for (i32 cz = floorDiv(lo.y - 16, R); cz <= floorDiv(hi.y + 16, R); ++cz)
        for (i32 cx = floorDiv(lo.x - 16, R); cx <= floorDiv(hi.x + 16, R); ++cx)
            if (std::optional<Plan> p = planRuin(*m_impl, m_params, g, ivec2(cx, cz))) {
                const ivec3 c = p->info.origin;
                discs.emplace_back(c.x, c.z, std::max(p->info.hi.x - c.x, p->info.hi.z - c.z) + 2);
            }
    return discs;
}

const char* toString(StructureKind kind) {
    switch (kind) {
    case StructureKind::Dungeon: return "dungeon";
    case StructureKind::Mineshaft: return "mineshaft";
    case StructureKind::Ruin: return "ruin";
    case StructureKind::Catacomb: return "catacomb";
    case StructureKind::Shipwreck: return "shipwreck";
    }
    return "?";
}

sim::GeneratedChestSource structureChestSource(std::shared_ptr<const StructurePass> structures) {
    return [s = std::move(structures)](const worldgen::Generator& g, world::ChunkCoord c,
                                       std::vector<sim::GeneratedChest>& out) { s->chestsInChunk(g, c, out); };
}

std::vector<sim::SpawnerRule> spawnerRules(const world::BlockRegistry& registry) {
    std::vector<sim::SpawnerRule> rules;
    for (const char* creature : {"gloomling", "bone_knight", "ash_imp"})
        if (std::optional<BlockId> b = registry.find(std::string("spawner_") + creature))
            rules.push_back({*b, creature});
    return rules;
}

ReservedGround worldReservedGround(std::shared_ptr<const TownPass> towns,
                                   std::shared_ptr<const StructurePass> structures) {
    return [towns = std::move(towns), structures = std::move(structures)](const worldgen::Generator& g, ivec2 lo,
                                                                          ivec2 hi) {
        std::vector<ivec3> discs;
        if (towns) {
            const i32 reach = std::max(hi.x - lo.x, hi.y - lo.y) + 256;
            for (const TownInfo& t : towns->townsNear(g, (lo + hi) / 2, reach))
                discs.emplace_back(t.centre.x, t.centre.z, t.radius + t.blend + 1);
        }
        if (structures)
            for (const ivec3& d : structures->ruinDiscs(g, lo, hi))
                discs.push_back(d);
        return discs;
    };
}

} // namespace dc::game
