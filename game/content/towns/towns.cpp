// Town sites, layout and chunk stamping.
//
// A town is planned once per cell (deterministic from the seed and the cell,
// then cached) and stamped into each chunk it touches: terraforming first (a
// flat disc at the plaza height that blends back into the hills), then roads,
// the fortress wall, and finally the structures in a fixed order.

#include "towns.hpp"

#include <algorithm>
#include <climits>
#include <cmath>
#include <mutex>
#include <unordered_map>

#include "dc/core/hash.hpp"
#include "dc/world/shapes.hpp"
#include "palette.hpp"
#include "templates.hpp"

namespace dc::game {

using namespace towns;
using world::BlockId;
using world::kInvalidBlock;

namespace {

constexpr u64 kSaltSite = 0x70776E5F73697465ull;   // "twn_site"
constexpr u64 kSaltLayout = 0x70776E5F6C61796Full; // "twn_layo"
constexpr u64 kSaltName = 0x70776E5F6E616D65ull;   // "twn_name"
constexpr u64 kSaltShops = 0x70776E5F73686F70ull;  // "twn_shop"
constexpr i16 kNoTarget = INT16_MIN;

enum class Ground : u8 { None, Road, Plaza, Wall, GatePillar };

i32 isqrt(i32 v) {
    if (v <= 0)
        return 0;
    i32 r = static_cast<i32>(std::sqrt(static_cast<double>(v)));
    while (r * r > v)
        --r;
    while ((r + 1) * (r + 1) <= v)
        ++r;
    return r;
}

i32 floorDiv(i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

struct SizeSpec {
    i32 radius, blend, plaza, arms;
    bool tower, wall;
    i32 ring; // radius of the lane that circles the town centre (0 = none)
};

SizeSpec sizeSpec(TownSize s) {
    switch (s) {
    case TownSize::Hamlet: return {30, 14, 4, 2, false, false, 15};
    case TownSize::Village: return {46, 16, 6, 4, true, false, 26};
    default: return {54, 16, 7, 4, true, true, 31};
    }
}

} // namespace

// A planned town: per-column terraforming and ground, plus placed structures.
struct Town {
    TownInfo info;
    i32 base = 0;
    i32 extent = 0; // radius + blend: half-size of the column grid
    i32 side = 0;   // 2 * extent + 1
    std::vector<i16> target;  // ground height per column, kNoTarget outside
    std::vector<i16> terrain; // natural surface height per column
    std::vector<Ground> ground;
    std::vector<Template> templates;
    std::vector<Placement> placements;
    const TownPalette* palette = nullptr;
    i32 minY = 0, maxY = 0;

    usize col(i32 lx, i32 lz) const { return static_cast<usize>((lz + extent) * side + (lx + extent)); }
    bool inGrid(i32 lx, i32 lz) const { return std::abs(lx) <= extent && std::abs(lz) <= extent; }
};

struct TownPass::Impl {
    std::array<TownPalette, kTownStyleCount> palettes;
    // Standing sign per style and facing (kInvalidBlock: no sign blocks registered).
    std::array<std::array<BlockId, world::kFacingCount>, kTownStyleCount> signs{};
    mutable std::mutex mutex;
    mutable std::unordered_map<u64, std::shared_ptr<const Town>> cache; // null = no town in the cell

    std::shared_ptr<const Town> town(const TownPass& pass, const worldgen::Generator& g, ivec2 cell) const;
    std::shared_ptr<const Town> plan(const TownPass& pass, const worldgen::Generator& g, ivec2 cell) const;
};

namespace {

u64 cellKey(const worldgen::Generator& g, ivec2 cell) {
    return hashCombine(g.seed().value, hashIvec3(cell.x, 0, cell.y));
}

// Candidate centre `attempt` for a cell (cheap: no terrain sampling). Centres
// keep the largest town extent clear of the cell edges, so towns never overlap.
ivec2 candidateCentre(const worldgen::Generator& g, const TownParams& P, ivec2 cell, u32 attempt) {
    if (P.homeTown && cell == ivec2(0))
        return ivec2(0);
    const u64 h = g.hashAt(ivec3(cell.x, static_cast<i32>(attempt), cell.y), kSaltSite);
    const i32 span = std::max(1, P.cellSize - 2 * (54 + 16 + 2));
    const i32 jx = static_cast<i32>(h % static_cast<u64>(span)) - span / 2;
    const i32 jz = static_cast<i32>((h >> 24) % static_cast<u64>(span)) - span / 2;
    return cell * P.cellSize + ivec2(jx, jz);
}

// Occupancy for layout: structures may not overlap each other or roads.
struct Occupancy {
    const Town& t;
    std::vector<u8> used;
    explicit Occupancy(const Town& town) : t(town), used(town.ground.size(), 0) {}
    bool freeFor(const Placement& p, i32 maxR, bool allowRoads) const {
        const ivec3 c = t.info.centre;
        for (i32 z = p.lo.z; z <= p.hi.z; ++z)
            for (i32 x = p.lo.x; x <= p.hi.x; ++x) {
                const i32 lx = x - c.x, lz = z - c.z;
                if (lx * lx + lz * lz > maxR * maxR || !t.inGrid(lx, lz))
                    return false;
                const usize i = t.col(lx, lz);
                if (used[i] || (!allowRoads && t.ground[i] != Ground::None))
                    return false;
            }
        return true;
    }
    void mark(ivec3 lo, ivec3 hi) {
        const ivec3 c = t.info.centre;
        for (i32 z = lo.z; z <= hi.z; ++z)
            for (i32 x = lo.x; x <= hi.x; ++x)
                if (t.inGrid(x - c.x, z - c.z))
                    used[t.col(x - c.x, z - c.z)] = 1;
    }
};

// Quarter turns that make a south-facing template face `dir`.
i32 turnsToFace(ivec2 dir) {
    if (dir == ivec2(0, 1))
        return 0;
    if (dir == ivec2(-1, 0))
        return 1;
    if (dir == ivec2(0, -1))
        return 2;
    return 3;
}

} // namespace

std::shared_ptr<const Town> TownPass::Impl::town(const TownPass& pass, const worldgen::Generator& g, ivec2 cell) const {
    const u64 key = cellKey(g, cell);
    {
        std::lock_guard lock(mutex);
        if (const auto it = cache.find(key); it != cache.end())
            return it->second;
    }
    auto planned = plan(pass, g, cell); // outside the lock; identical whoever computes it
    std::lock_guard lock(mutex);
    if (cache.size() > 512)
        cache.clear();
    return cache.emplace(key, std::move(planned)).first->second;
}

std::shared_ptr<const Town> TownPass::Impl::plan(const TownPass& pass, const worldgen::Generator& g, ivec2 cell) const {
    const TownParams& P = pass.m_params;
    const worldgen::GeneratorParams& GP = g.params();
    const bool home = P.homeTown && cell == ivec2(0);
    const u64 h = g.hashAt(ivec3(cell.x, 0, cell.y), kSaltSite);
    if (!home) {
        const u64 roll = (h >> 40) & 0xFFFFFF;
        if (static_cast<f64>(roll) >= static_cast<f64>(P.townChance) * 16777216.0)
            return nullptr;
    }
    Rng rng{hashCombine(h, kSaltLayout)};
    const i32 roll = rng.range(0, 99);
    const bool timberHamlet = rng.chance(30);

    // Site: try up to 12 centres and keep the first on dry, gentle ground. The
    // plaza sits at the mean height of the samples; the home town uses the
    // natural height at the origin (at least seaLevel + 1), so the spawn lands on the plaza.
    ivec2 c2{0};
    i32 base = 0;
    bool found = false;
    for (u32 attempt = 0; attempt < 12u && !found; ++attempt) {
        c2 = candidateCentre(g, P, cell, attempt);
        if (home) {
            // Never below sea level + 1, so the plaza (and the spawn on it) stays dry.
            base = std::max(g.surfaceHeight(0, 0), GP.seaLevel + 1);
            found = true;
            break;
        }
        static constexpr i32 kDx[12] = {100, 87, 50, 0, -50, -87, -100, -87, -50, 0, 50, 87};
        static constexpr i32 kDz[12] = {0, 50, 87, 100, 87, 50, 0, -50, -87, -100, -87, -50};
        std::array<i32, 25> hs{};
        usize k = 0;
        hs[k++] = g.surfaceHeight(c2.x, c2.y);
        for (usize j = 0; j < 12; ++j)
            for (i32 r : {27, 54})
                hs[k++] = g.surfaceHeight(c2.x + kDx[j] * r / 100, c2.y + kDz[j] * r / 100);
        i32 sum = 0, lowest = INT32_MAX;
        for (i32 v : hs) {
            sum += v;
            lowest = std::min(lowest, v);
        }
        base = floorDiv(sum, static_cast<i32>(hs.size()));
        i32 dev = 0;
        for (i32 v : hs)
            dev = std::max(dev, std::abs(v - base));
        // A dry plaza; low ground round it is raised to the plaza by terraforming.
        found = base >= GP.seaLevel + 2 && lowest >= GP.seaLevel - 8 && dev <= P.maxSlope;
    }
    if (!found)
        return nullptr;

    // Style and size: cheerful near the start, gloomy hamlets only far out.
    const i32 dist = static_cast<i32>(std::sqrt(static_cast<f64>(c2.x) * c2.x + static_cast<f64>(c2.y) * c2.y));
    TownStyle style = TownStyle::Timber;
    TownSize size = TownSize::Village;
    // The biome under the plaza picks desert and alpine styles (docs/biomes.md).
    const worldgen::Biome biome = g.biomeAt(c2.x, c2.y, base);
    const bool dry = biome == worldgen::Biome::Desert || biome == worldgen::Biome::Badlands ||
                     biome == worldgen::Biome::Savanna;
    const bool cold = biome == worldgen::Biome::SnowyPlains || biome == worldgen::Biome::Taiga ||
                      biome == worldgen::Biome::SnowyPeaks;
    if (!home && (dry || cold)) {
        style = dry ? TownStyle::Desert : TownStyle::Alpine;
        size = roll < 30 ? TownSize::Hamlet : roll < 75 ? TownSize::Village : TownSize::Town;
    } else if (!home) {
        if (dist >= P.gloomyDistance && roll < 25) {
            style = TownStyle::Blackwood;
            size = TownSize::Hamlet;
        } else if (roll < 65) {
            size = timberHamlet ? TownSize::Hamlet : TownSize::Village;
        } else {
            style = TownStyle::Fortress;
            size = TownSize::Town;
        }
    }
    const SizeSpec S = sizeSpec(size);

    auto t = std::make_shared<Town>();
    TownInfo& info = t->info;
    info.cell = cell;
    info.centre = ivec3(c2.x, base, c2.y);
    info.style = style;
    info.size = size;
    info.radius = S.radius;
    info.blend = S.blend;
    t->base = base;
    t->palette = &palettes[static_cast<usize>(style)];
    t->extent = S.radius + S.blend;
    t->side = 2 * t->extent + 1;
    const usize n = static_cast<usize>(t->side * t->side);
    t->target.assign(n, kNoTarget);
    t->terrain.assign(n, 0);
    t->ground.assign(n, Ground::None);

    // ---- Terraform targets: flat disc, then a linear blend back to the terrain.
    i32 maxTerrain = base;
    for (i32 lz = -t->extent; lz <= t->extent; ++lz)
        for (i32 lx = -t->extent; lx <= t->extent; ++lx) {
            const i32 d = isqrt(lx * lx + lz * lz);
            if (d > t->extent)
                continue;
            const usize i = t->col(lx, lz);
            const i32 th = g.surfaceHeight(c2.x + lx, c2.y + lz);
            t->terrain[i] = static_cast<i16>(th);
            maxTerrain = std::max(maxTerrain, th);
            t->target[i] = static_cast<i16>(d <= S.radius ? base : base + (th - base) * (d - S.radius) / S.blend);
        }

    // ---- Roads: a plaza and straight arms out past the edge.
    std::array<ivec2, 4> dirs = {ivec2(0, -1), ivec2(1, 0), ivec2(0, 1), ivec2(-1, 0)};
    const i32 rot = rng.range(0, 3);
    std::rotate(dirs.begin(), dirs.begin() + rot, dirs.end());
    std::vector<ivec2> arms;
    if (S.arms == 2) {
        arms = {dirs[0], rng.chance(50) ? dirs[2] : dirs[1]};
    } else {
        arms = {dirs[0], dirs[1], dirs[2], dirs[3]};
        if (!home && rng.chance(35))
            arms.pop_back();
    }
    auto setGround = [&](i32 lx, i32 lz, Ground gk) {
        if (t->inGrid(lx, lz) && t->target[t->col(lx, lz)] != kNoTarget)
            t->ground[t->col(lx, lz)] = gk;
    };
    for (i32 lz = -S.plaza; lz <= S.plaza; ++lz)
        for (i32 lx = -S.plaza; lx <= S.plaza; ++lx)
            setGround(lx, lz, Ground::Plaza);
    t->templates.push_back(buildChurch(S.tower, rng.next())); // always templates[0]
    const i32 churchT = S.radius - (S.tower ? 22 : 13) - (S.wall ? 3 : 0);
    for (usize a = 0; a < arms.size(); ++a) {
        const ivec2 D = arms[a], Pp = rotateXZ(D, 1);
        const i32 end = a == 0 ? churchT : S.radius + S.blend - 1;
        for (i32 s = S.plaza + 1; s <= end; ++s)
            for (i32 k = -1; k <= 1; ++k) {
                const ivec2 p = D * s + Pp * k;
                setGround(p.x, p.y, Ground::Road);
            }
    }
    if (S.ring > 0) {
        for (i32 lz = -S.ring - 1; lz <= S.ring + 1; ++lz)
            for (i32 lx = -S.ring - 1; lx <= S.ring + 1; ++lx) {
                const i32 d = isqrt(lx * lx + lz * lz);
                if (d >= S.ring && d <= S.ring + 1 && t->ground[t->col(lx, lz)] == Ground::None)
                    setGround(lx, lz, Ground::Road);
            }
    }
    if (S.wall) {
        for (i32 lz = -S.radius; lz <= S.radius; ++lz)
            for (i32 lx = -S.radius; lx <= S.radius; ++lx) {
                const i32 d = isqrt(lx * lx + lz * lz);
                if (d < S.radius - 1 || d > S.radius)
                    continue;
                Ground gk = Ground::Wall;
                for (const ivec2 D : arms) {
                    const i32 across = std::abs(D.x != 0 ? lz : lx);
                    const i32 along = D.x != 0 ? lx * D.x : lz * D.y;
                    if (along > 0 && across <= 1)
                        gk = Ground::Road;
                    else if (along > 0 && across <= 3 && gk != Ground::Road)
                        gk = Ground::GatePillar;
                }
                setGround(lx, lz, gk);
            }
    }

    // ---- Structures. Templates are stored first so placements can point at them.
    Occupancy occ(*t);
    const ivec3 C = info.centre;
    struct Pending {
        usize tmpl;
        ivec3 pos;
        i32 turns;
    };
    std::vector<Pending> pending;
    auto addTemplate = [&](Template tm) {
        t->templates.push_back(std::move(tm));
        return t->templates.size() - 1;
    };
    auto tryPlace = [&](usize ti, ivec3 pos, i32 turns, i32 maxR, bool allowRoads) {
        const Placement pl = place(t->templates[ti].structure, pos, turns);
        // Only the footprint above ground has to be free (crypts and wells reach below roads).
        if (!occ.freeFor(pl, maxR, allowRoads))
            return false;
        occ.mark(pl.lo, pl.hi);
        pending.push_back({ti, pos, turns});
        return true;
    };

    // Church at the end of the first arm, facing the plaza. Its crypt runs
    // under the road, so the check ignores roads.
    {
        const ivec2 D = arms[0];
        const ivec3 pos = C + ivec3(D.x * churchT, 0, D.y * churchT);
        tryPlace(0, pos, turnsToFace(-D), S.radius + S.blend, true);
    }
    // Well in one plaza quadrant (the centre stays clear for spawning),
    // benches in another, and the shops round the plaza's edge.
    {
        const usize well = addTemplate(buildWell());
        const i32 q = S.plaza >= 6 ? 4 : 3;
        tryPlace(well, C + ivec3(q + 1, 0, q + 3), 0, S.radius, true); // keeps the 5 x 5 round the spawn open
        if (S.plaza >= 6) {
            (void)rng.next(); // the old market stalls' seeds: the rest of the layout stays as it was
            (void)rng.next();
        }
        // Shops (trading, docs/trading.md) just outside the plaza, facing in:
        // one per trade, as many as the town's size allows. The shopkeeper
        // walks there from home by day; the workstation sets their trade.
        {
            Rng shopRng{hashCombine(h, kSaltShops)};
            std::array<Role, 7> trades = {Role::Hay,      Role::Furnace,      Role::Workbench,       Role::Campfire,
                                          Role::Bookshelf, Role::BrewingStand, Role::CartographyTable};
            for (usize i = trades.size() - 1; i > 0; --i)
                std::swap(trades[i], trades[static_cast<usize>(shopRng.range(0, static_cast<i32>(i)))]);
            const usize want = size == TownSize::Hamlet ? 3u : size == TownSize::Village ? 5u : 7u;
            std::vector<std::pair<ivec2, ivec2>> spots; // (anchor offset, outward normal)
            for (const ivec2 out : {ivec2(0, -1), ivec2(1, 0), ivec2(0, 1), ivec2(-1, 0)})
                for (i32 along : {-4, 4}) {
                    const ivec2 tangent = rotateXZ(out, 1);
                    spots.push_back({out * (S.plaza + 1) + tangent * along, out});
                }
            for (usize i = spots.size() - 1; i > 0; --i)
                std::swap(spots[i], spots[static_cast<usize>(shopRng.range(0, static_cast<i32>(i)))]);
            usize placed = 0;
            for (const auto& [at, out] : spots) {
                if (placed == want)
                    break;
                const usize ti = addTemplate(buildShop(trades[placed], shopRng.next()));
                if (tryPlace(ti, C + ivec3(at.x, 0, at.y), turnsToFace(-out), S.radius, false))
                    ++placed;
                else
                    t->templates.pop_back();
            }
        }
        const usize bench = addTemplate(buildBench());
        tryPlace(bench, C + ivec3(-q, 0, q - 1), 2, S.radius, true);
        tryPlace(bench, C + ivec3(-q + 1, 0, q - 1), 2, S.radius, true);
        const usize lamp = addTemplate(buildLampPost());
        for (i32 sx : {-1, 1})
            for (i32 sz : {-1, 1}) {
                const ivec3 p = C + ivec3(sx * (S.plaza + 1), 0, sz * (S.plaza + 1));
                if (t->ground[t->col(p.x - C.x, p.z - C.z)] == Ground::None)
                    tryPlace(lamp, p, 0, S.radius, false);
            }
    }
    // Houses down both sides of every arm, facing the road, with gardens in some gaps.
    const usize lampT = addTemplate(buildLampPost());
    const i32 houseR = S.radius - (S.wall ? 3 : 1);
    bool tavernPlaced = false;
    for (usize a = 0; a < arms.size(); ++a) {
        const ivec2 D = arms[a], Pp = rotateXZ(D, 1);
        const i32 limit = a == 0 ? churchT - 1 : houseR;
        for (i32 side : {-1, 1}) {
            i32 s = S.plaza + 2;
            i32 misses = 0;
            while (s < limit && misses < 6) {
                HouseSpec hs;
                hs.tavern = !tavernPlaced && a == arms.size() - 1 && style != TownStyle::Blackwood;
                hs.width = hs.tavern ? rng.range(9, 10) : rng.range(5, 8);
                hs.depth = hs.tavern ? 7 : rng.range(5, 7);
                hs.floors = hs.tavern ? 2 : (rng.chance(style == TownStyle::Fortress ? 55 : 30) ? 2 : 1);
                hs.chimney = rng.chance(50);
                hs.altRoof = rng.chance(35); // shingles instead of thatch on about a third of timber houses (and the tavern sometimes)
                hs.seed = rng.next();
                const ivec2 door2 = D * (s + hs.width / 2) + Pp * (side * 2);
                const ivec3 pos = C + ivec3(door2.x, 0, door2.y);
                const usize ti = addTemplate(buildHouse(hs));
                if (tryPlace(ti, pos, turnsToFace(Pp * -side), houseR, false)) {
                    tavernPlaced |= hs.tavern;
                    s += hs.width + rng.range(1, 2);
                    misses = 0;
                    if (rng.chance(40)) {
                        const i32 gw = rng.range(3, 4), gd = rng.range(3, 4);
                        const ivec2 g2 = D * (s + gw / 2) + Pp * (side * 2);
                        const usize gi = addTemplate(buildGarden(gw, gd, rng.next()));
                        if (tryPlace(gi, C + ivec3(g2.x, 0, g2.y), turnsToFace(Pp * -side), houseR, false))
                            s += gw + 1;
                        else
                            t->templates.pop_back();
                    }
                } else {
                    t->templates.pop_back();
                    s += 1;
                    ++misses;
                }
            }
            // Lamp posts along the verge.
            for (i32 sl = S.plaza + 4; sl < limit; sl += 9) {
                const ivec2 p2 = D * sl + Pp * (side * 2);
                tryPlace(lampT, C + ivec3(p2.x, 0, p2.y), 0, houseR, false);
            }
        }
    }

    // Houses round the ring lane, facing in toward the centre (candidates in a
    // fixed scan order, a random share of them skipped so the ring stays loose).
    if (S.ring > 0) {
        // Outside the lane facing in, and inside it facing out. Where the lane
        // runs diagonally a house needs to sit further back to clear it.
        for (i32 off : {2, -2, 3, -3, 4, -4}) {
            const i32 at = S.ring + (off > 0 ? 1 + off : off);
            for (i32 lz = -at - 1; lz <= at + 1; ++lz)
                for (i32 lx = -at - 1; lx <= at + 1; ++lx) {
                    if (isqrt(lx * lx + lz * lz) != at || rng.chance(60))
                        continue;
                    const i32 sign = off > 0 ? -1 : 1; // toward the centre when outside the lane
                    const ivec2 face = std::abs(lx) > std::abs(lz) ? ivec2(lx > 0 ? sign : -sign, 0)
                                                                   : ivec2(0, lz > 0 ? sign : -sign);
                    HouseSpec hs;
                    hs.width = rng.range(5, 7);
                    hs.depth = rng.range(5, 6);
                    hs.floors = rng.chance(style == TownStyle::Fortress ? 50 : 25) ? 2 : 1;
                    hs.chimney = rng.chance(50);
                    hs.altRoof = rng.chance(35);
                    hs.seed = rng.next();
                    const usize ti = addTemplate(buildHouse(hs));
                    if (!tryPlace(ti, C + ivec3(lx, 0, lz), turnsToFace(face), houseR, false))
                        t->templates.pop_back();
                }
        }
    }
    // A few trees (bare ones in the gloomy hamlets) wherever there is room.
    for (i32 k = 0, placed = 0; k < 60 && placed < (size == TownSize::Hamlet ? 4 : 9); ++k) {
        const i32 lx = rng.range(-houseR, houseR), lz = rng.range(-houseR, houseR);
        const usize ti = addTemplate(buildTree(rng.next()));
        // The tree's crown is 5 x 5: keep a clear margin round it.
        if (tryPlace(ti, C + ivec3(lx, 0, lz), 0, houseR, false))
            ++placed;
        else
            t->templates.pop_back();
    }

    // Welcome signs where each road leaves the plaza, on a free verge spot.
    // Planned after everything else and taking no layout randomness, so the
    // rest of the town is laid out exactly as before signs existed.
    info.name = townName(hashCombine(h, kSaltName), style);
    if (signs[static_cast<usize>(style)][0] != kInvalidBlock) {
        for (const ivec2 D : arms) {
            const ivec2 Pp = rotateXZ(D, 1);
            bool placed = false;
            for (i32 s = S.plaza + 1; s <= S.plaza + 3 && !placed; ++s)
                for (i32 side : {1, -1}) {
                    const ivec2 l = D * s + Pp * (side * 2);
                    if (!t->inGrid(l.x, l.y) || t->target[t->col(l.x, l.y)] != C.y)
                        continue;
                    const ivec3 pos = C + ivec3(l.x, 1, l.y);
                    Placement pl;
                    pl.pos = pl.lo = pl.hi = pos;
                    if (!occ.freeFor(pl, S.radius, false))
                        continue;
                    occ.mark(pos, pos);
                    const world::Facing facing = D == ivec2(0, -1) ? world::Facing::North
                                                 : D == ivec2(1, 0) ? world::Facing::East
                                                 : D == ivec2(0, 1) ? world::Facing::South
                                                                    : world::Facing::West;
                    TownSign sign;
                    sign.pos = pos;
                    sign.block = signs[static_cast<usize>(style)][static_cast<usize>(facing)];
                    sign.lines = {"", "Welcome to", info.name, ""};
                    info.signs.push_back(sign);
                    placed = true;
                    break;
                }
        }
    }

    // Placements point into t->templates, which no longer changes.
    i32 minY = base, maxY = maxTerrain;
    for (const Pending& p : pending) {
        Placement pl = place(t->templates[p.tmpl].structure, p.pos, p.turns);
        minY = std::min(minY, pl.lo.y);
        maxY = std::max(maxY, pl.hi.y);
        for (const TemplatePoi& poi : t->templates[p.tmpl].pois)
            info.pois.push_back({toWorld(pl, poi.pos), poi.kind});
        if (const Template& tm = t->templates[p.tmpl]; tm.hasSign && signs[static_cast<usize>(style)][0] != kInvalidBlock) {
            // Its text faces the template's front (south), turned with it.
            const ivec2 front = rotateXZ(ivec2(0, 1), p.turns);
            const world::Facing facing = front == ivec2(0, -1) ? world::Facing::North
                                         : front == ivec2(1, 0) ? world::Facing::East
                                         : front == ivec2(0, 1) ? world::Facing::South
                                                                : world::Facing::West;
            TownSign sign;
            sign.pos = toWorld(pl, tm.sign);
            sign.block = signs[static_cast<usize>(style)][static_cast<usize>(facing)];
            sign.lines = {"", tm.signTitle, "", ""};
            info.signs.push_back(sign);
        }
        if (p.tmpl == 0) {
            info.cellarEntrance = toWorld(pl, t->templates[0].cellarEntrance);
            info.cryptGate = toWorld(pl, t->templates[0].cryptGate);
        }
        t->placements.push_back(pl);
    }
    t->minY = std::min(minY, base - 4);
    t->maxY = std::max(maxY, base + 24);
    return t;
}

TownPass::TownPass(const world::BlockRegistry& registry, const TownParams& params)
    : m_params(params), m_impl(std::make_unique<Impl>()) {
    for (usize s = 0; s < m_impl->palettes.size(); ++s)
        m_impl->palettes[s] = makeTownPalette(registry, static_cast<TownStyle>(s));
    // Signs in the town's own wood: oak, pine in the mountains, blackwood in the gloom.
    for (usize s = 0; s < kTownStyleCount; ++s) {
        const auto style = static_cast<TownStyle>(s);
        const char* wood = style == TownStyle::Alpine ? "pine_sign" : style == TownStyle::Blackwood ? "blackwood_sign" : "oak_sign";
        auto family = registry.find(wood);
        if (!family)
            family = registry.find("oak_sign");
        for (u32 f = 0; f < world::kFacingCount; ++f)
            m_impl->signs[s][f] = family ? world::shapedVariant(registry, *family, static_cast<world::Facing>(f), false)
                                         : kInvalidBlock;
        if (std::find(m_impl->signs[s].begin(), m_impl->signs[s].end(), kInvalidBlock) != m_impl->signs[s].end())
            m_impl->signs[s].fill(kInvalidBlock);
    }
}

TownPass::~TownPass() = default;

std::optional<TownInfo> TownPass::townInCell(const worldgen::Generator& g, ivec2 cell) const {
    const auto t = m_impl->town(*this, g, cell);
    if (!t)
        return std::nullopt;
    return t->info;
}

std::vector<TownInfo> TownPass::townsNear(const worldgen::Generator& g, ivec2 xz, i32 radius) const {
    std::vector<TownInfo> out;
    const i32 S = m_params.cellSize;
    const i32 c0x = floorDiv(xz.x - radius + S / 2, S), c1x = floorDiv(xz.x + radius + S / 2, S);
    const i32 c0z = floorDiv(xz.y - radius + S / 2, S), c1z = floorDiv(xz.y + radius + S / 2, S);
    for (i32 cz = c0z; cz <= c1z; ++cz)
        for (i32 cx = c0x; cx <= c1x; ++cx) {
            const auto t = m_impl->town(*this, g, {cx, cz});
            if (!t)
                continue;
            const i64 dx = t->info.centre.x - xz.x, dz = t->info.centre.z - xz.y;
            if (dx * dx + dz * dz <= static_cast<i64>(radius) * radius)
                out.push_back(t->info);
        }
    std::sort(out.begin(), out.end(), [&](const TownInfo& a, const TownInfo& b) {
        const i64 da = (i64(a.centre.x) - xz.x) * (a.centre.x - xz.x) + (i64(a.centre.z) - xz.y) * (a.centre.z - xz.y);
        const i64 db = (i64(b.centre.x) - xz.x) * (b.centre.x - xz.x) + (i64(b.centre.z) - xz.y) * (b.centre.z - xz.y);
        return da != db ? da < db : (a.cell.x != b.cell.x ? a.cell.x < b.cell.x : a.cell.y < b.cell.y);
    });
    return out;
}

namespace {

// Dense copy of the chunk being stamped (ChunkData::set on a palette chunk is
// far slower than writing an array).
struct Dense {
    std::array<BlockId, world::kChunkVolume>& v;
    BlockId get(ivec3 l) const { return v[world::localIndex(l)]; }
    void set(ivec3 l, BlockId id) { v[world::localIndex(l)] = id; }
};

// `sea`/`water`: open space at or below sea level holds water (as in
// generation), so terraforming that lowers a column under the sea floods it
// instead of leaving a dry pit with the sea standing a block above its grass.
void stampTown(const Town& t, world::ChunkCoord coord, Dense chunk, i32 sea, BlockId water) {
    const ivec3 o = coord.origin();
    const ivec3 C = t.info.centre;
    const TownPalette& pal = *t.palette;
    const BlockId grass = pal.get(Role::Ground), soil = pal.get(Role::Soil);
    auto setIf = [&](ivec3 local, BlockId id) {
        if (id != kInvalidBlock)
            chunk.set(local, id);
    };

    // ---- Terraforming, roads and the fortress wall, column by column.
    const i32 x0 = std::max(o.x, C.x - t.extent), x1 = std::min(o.x + world::kChunkSize - 1, C.x + t.extent);
    const i32 z0 = std::max(o.z, C.z - t.extent), z1 = std::min(o.z + world::kChunkSize - 1, C.z + t.extent);
    const i32 yLo = o.y, yHi = o.y + world::kChunkSize - 1;
    for (i32 z = z0; z <= z1; ++z)
        for (i32 x = x0; x <= x1; ++x) {
            const usize i = t.col(x - C.x, z - C.z);
            const i32 target = t.target[i];
            if (target == kNoTarget)
                continue;
            const i32 terrain = t.terrain[i];
            const bool disc = target == t.base && isqrt((x - C.x) * (x - C.x) + (z - C.z) * (z - C.z)) <= t.info.radius;
            BlockId top = grass;
            switch (t.ground[i]) {
            case Ground::Road: top = pal.get(Role::Road); break;
            case Ground::Plaza: top = pal.get(Role::Plaza); break;
            case Ground::Wall:
            case Ground::GatePillar: top = pal.get(Role::Foundation); break;
            default: break;
            }
            const bool flooded = water != world::kAir && target < sea;
            if (flooded && top == grass)
                top = soil; // no grass under the sea
            // Fill under the new surface (plugging shallow caves), clear above it.
            const i32 fillFrom = std::min(terrain, target) - 3;
            // Clear well above both the old and the new ground, so trees and
            // anything else earlier passes stood on the old ground go too.
            const i32 clearTo = std::max(terrain, target) + (disc ? 24 : 12);
            const i32 a = std::max(yLo, fillFrom), b = std::min(yHi, clearTo);
            for (i32 y = a; y <= b; ++y) {
                const ivec3 l(x - o.x, y - o.y, z - o.z);
                if (y < target) {
                    if (y >= terrain - 3 || chunk.get(l) == world::kAir)
                        chunk.set(l, soil);
                } else if (y == target) {
                    chunk.set(l, top);
                } else {
                    chunk.set(l, flooded && y <= sea ? water : world::kAir);
                }
            }
            if (t.ground[i] == Ground::Wall || t.ground[i] == Ground::GatePillar) {
                const bool pillar = t.ground[i] == Ground::GatePillar;
                const i32 h = pillar ? 7 : 5;
                for (i32 y = target + 1; y <= target + h + 1; ++y) {
                    if (y < yLo || y > yHi)
                        continue;
                    const ivec3 l(x - o.x, y - o.y, z - o.z);
                    if (y <= target + h)
                        setIf(l, pal.get(pillar ? Role::Foundation : Role::Wall));
                    else if (pillar)
                        setIf(l, pal.get(Role::Light));
                    else if (((x + z) & 1) == 0)
                        setIf(l, pal.get(Role::Wall)); // crenellations
                }
            }
        }

    // ---- Structures.
    for (const Placement& p : t.placements) {
        const ivec3 lo = glm::max(p.lo, o), hi = glm::min(p.hi, o + (world::kChunkSize - 1));
        if (lo.x > hi.x || lo.y > hi.y || lo.z > hi.z)
            continue;
        const Structure& s = *p.structure;
        const i32 inv = (4 - p.turns) & 3;
        for (i32 y = lo.y; y <= hi.y; ++y)
            for (i32 z = lo.z; z <= hi.z; ++z)
                for (i32 x = lo.x; x <= hi.x; ++x) {
                    const ivec2 r = rotateXZ(ivec2(x - p.pos.x, z - p.pos.z), inv);
                    const ivec3 c = ivec3(r.x, y - p.pos.y, r.y) + s.anchor;
                    const Cell cell = s.at(c);
                    if (cell.role == Role::Keep)
                        continue;
                    const Cell turned{cell.role, isOriented(cell.role) ? rotated(cell.facing, p.turns) : cell.facing};
                    setIf(ivec3(x, y, z) - o, pal.get(turned));
                }
    }

    // ---- Welcome signs (their text comes from TownPass::signsInChunk).
    for (const TownSign& s : t.info.signs) {
        const ivec3 l = s.pos - o;
        if (world::isLocalInBounds(l))
            chunk.set(l, s.block);
    }
}

} // namespace

void TownPass::apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const ivec3 o = coord.origin();
    const worldgen::GeneratorParams& GP = g.params();
    // Towns live between the deepest crypt and the tallest tower over the highest hill.
    if (o.y > GP.seaLevel + GP.surfaceAmplitude + 48 || o.y + world::kChunkSize < GP.seaLevel - GP.surfaceAmplitude - 32)
        return;
    const i32 S = m_params.cellSize;
    // A town never leaves its cell, so only the cells under the chunk matter.
    const i32 c0x = floorDiv(o.x + S / 2, S), c1x = floorDiv(o.x + 31 + S / 2, S);
    const i32 c0z = floorDiv(o.z + S / 2, S), c1z = floorDiv(o.z + 31 + S / 2, S);
    static thread_local std::array<BlockId, world::kChunkVolume> dense;
    bool copied = false;
    for (i32 cz = c0z; cz <= c1z; ++cz)
        for (i32 cx = c0x; cx <= c1x; ++cx) {
            const auto t = m_impl->town(*this, g, {cx, cz});
            if (!t || t->info.centre.x + t->extent < o.x || t->info.centre.x - t->extent > o.x + 31 ||
                t->info.centre.z + t->extent < o.z || t->info.centre.z - t->extent > o.z + 31 || t->maxY < o.y ||
                t->minY > o.y + 31)
                continue;
            if (!copied) {
                chunk.copyTo(dense);
                copied = true;
            }
            stampTown(*t, coord, Dense{dense}, GP.seaLevel, g.worldgenBlocks().water);
        }
    if (copied)
        chunk.copyFrom(dense);
}

void TownPass::signsInChunk(const worldgen::Generator& g, world::ChunkCoord coord,
                            std::vector<world::SignText>& out) const {
    const ivec3 o = coord.origin();
    const worldgen::GeneratorParams& GP = g.params();
    if (o.y > GP.seaLevel + GP.surfaceAmplitude + 48 || o.y + world::kChunkSize < GP.seaLevel - GP.surfaceAmplitude - 32)
        return;
    const i32 S = m_params.cellSize;
    const i32 c0x = floorDiv(o.x + S / 2, S), c1x = floorDiv(o.x + 31 + S / 2, S);
    const i32 c0z = floorDiv(o.z + S / 2, S), c1z = floorDiv(o.z + 31 + S / 2, S);
    for (i32 cz = c0z; cz <= c1z; ++cz)
        for (i32 cx = c0x; cx <= c1x; ++cx) {
            const auto t = m_impl->town(*this, g, {cx, cz});
            if (!t)
                continue;
            for (const TownSign& s : t->info.signs)
                if (world::chunkOf(s.pos) == coord)
                    out.push_back({s.pos, s.lines});
        }
}

std::string townName(u64 seed, TownStyle style) {
    static constexpr const char* kFirst[] = {"Brook", "Honey", "Willow", "Clover", "Amber", "Thistle", "Bramble",
                                             "Maple", "Fern", "Moss", "Pebble", "Briar", "Hazel", "Mill", "Elder",
                                             "Apple", "Rose", "Sunny", "Oak", "Lark", "Button", "Plum", "Bell"};
    static constexpr const char* kLast[] = {"ford", "dale", "wick", "by", "stead", "ton", "field", "mere",
                                            "hollow", "brook", "vale", "combe", "haven", "worth", "bury", "well"};
    static constexpr const char* kGloomFirst[] = {"Grim", "Raven", "Gloam", "Mourn", "Ash", "Crow", "Dusk", "Hollow",
                                                  "Bleak", "Wither", "Shade", "Thorn"};
    static constexpr const char* kGloomLast[] = {"moor", "fell", "marsh", "gate", "barrow", "mire", "holt", "wold"};
    const bool gloomy = style == TownStyle::Blackwood;
    const u64 a = hashCombine(seed, 1), b = hashCombine(seed, 2);
    std::string name = gloomy ? kGloomFirst[a % std::size(kGloomFirst)] : kFirst[a % std::size(kFirst)];
    name += gloomy ? kGloomLast[b % std::size(kGloomLast)] : kLast[b % std::size(kLast)];
    if (name.size() > world::kSignLineChars)
        name.resize(world::kSignLineChars);
    return name;
}

const char* toString(TownStyle s) {
    switch (s) {
    case TownStyle::Timber: return "timber";
    case TownStyle::Fortress: return "fortress";
    case TownStyle::Desert: return "desert";
    case TownStyle::Alpine: return "alpine";
    default: return "blackwood";
    }
}

} // namespace dc::game
