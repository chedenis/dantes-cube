#include "hell.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>

#include "dc/core/hash.hpp"
#include "dc/world/coords.hpp"
#include "dc/world/shapes.hpp"

namespace dc::game {

using world::BlockId;
using world::kInvalidBlock;

namespace {

constexpr u64 kSaltFortress = 0x466F727472657331ull; // "Fortres1"
constexpr u64 kSaltVoxel = 0x48656C6C566F786Cull;    // "HellVoxl"
constexpr u64 kSaltLair = 0x4C61697253697465ull;     // "LairSite"

struct Rng {
    u64 s;
    u64 next() {
        s += 0x9E3779B97F4A7C15ull;
        return mix64(s);
    }
    i32 range(i32 lo, i32 hi) { return lo + static_cast<i32>(next() % static_cast<u64>(hi - lo + 1)); }
    bool chance(f32 p) { return static_cast<f32>(next() >> 40) * (1.0f / 16777216.0f) < p; }
};

i32 floorDiv(i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

bool overlaps(ivec3 alo, ivec3 ahi, ivec3 blo, ivec3 bhi) {
    return alo.x <= bhi.x && ahi.x >= blo.x && alo.y <= bhi.y && ahi.y >= blo.y && alo.z <= bhi.z &&
           ahi.z >= blo.z;
}

// +X, +Z, -X, -Z.
constexpr std::array<ivec3, 4> kDirs{ivec3(1, 0, 0), ivec3(0, 0, 1), ivec3(-1, 0, 0), ivec3(0, 0, -1)};
ivec3 lateralOf(ivec3 d) { return ivec3(-d.z, 0, d.x); }

// A material: block a, or b for pb percent of voxels (by a hash of the voxel).
struct Mat {
    BlockId a = kInvalidBlock;
    BlockId b = kInvalidBlock;
    u8 pb = 0;
    BlockId pick(u64 h) const { return b != kInvalidBlock && h % 100u < pb ? b : a; }
};

enum class Mode : u8 {
    Set,   // always
    Solid, // only over blocks that are not air (seals lava and caves into walls, keeps open air open)
    Air,   // only over air and fluids (supports under bridges)
};

enum class Shape : u8 { Box, Disc, Ring }; // Ring: rmin < r <= rmax (XZ distance from `centre`)

struct Op {
    ivec3 lo{0}, hi{0};
    Mat mat;
    Mode mode = Mode::Set;
    Shape shape = Shape::Box;
    ivec2 centre{0};
    f32 rmin2 = 0.0f, rmax2 = 0.0f; // squared radii (voxel centres)
};

} // namespace

struct HellPass::Plan {
    FortressInfo info;
    std::vector<Op> ops;
    std::vector<Op> last; // chests, spawners, signs: after everything else

    void add(ivec3 a, ivec3 b, Mat m, Mode mode = Mode::Set) {
        Op op;
        op.lo = glm::min(a, b);
        op.hi = glm::max(a, b);
        op.mat = m;
        op.mode = mode;
        push(op);
    }
    void ring(ivec2 c, f32 rmin, f32 rmax, i32 y0, i32 y1, Mat m, Mode mode = Mode::Set) {
        Op op;
        const i32 r = static_cast<i32>(std::ceil(rmax));
        op.lo = ivec3(c.x - r, y0, c.y - r);
        op.hi = ivec3(c.x + r, y1, c.y + r);
        op.mat = m;
        op.mode = mode;
        op.shape = rmin < 0.0f ? Shape::Disc : Shape::Ring;
        op.centre = c;
        op.rmin2 = rmin < 0.0f ? 0.0f : rmin * rmin;
        op.rmax2 = rmax * rmax;
        push(op);
    }
    void place(ivec3 p, Mat m) {
        add(p, p, m);
        last.push_back(ops.back());
        ops.pop_back();
    }
    void push(const Op& op) {
        if (op.mat.a == kInvalidBlock)
            return;
        if (ops.empty() && last.empty()) {
            info.lo = op.lo;
            info.hi = op.hi;
        } else {
            info.lo = glm::min(info.lo, op.lo);
            info.hi = glm::max(info.hi, op.hi);
        }
        ops.push_back(op);
    }
};

struct HellPass::Impl {
    const world::BlockRegistry* registry = nullptr;
    Mat air, brick, floorBrick, lantern, abyss, lava, chest;
    BlockId spawnerCinder = kInvalidBlock, spawnerImp = kInvalidBlock;
    BlockId sign = kInvalidBlock;                         // standing blackwood sign facing south (+Z)
    std::array<BlockId, 4> ladder{kInvalidBlock, kInvalidBlock, kInvalidBlock, kInvalidBlock}; // N E S W

    BlockId find(std::string_view name, BlockId fallback = kInvalidBlock) const {
        return registry->find(name).value_or(fallback);
    }
    bool solid(BlockId b) const { return b < registry->size() && registry->info(b).solid; }
};

namespace {

using Plan = HellPass::Plan;
using Impl = HellPass::Impl;

i32 abyssTopOf(const worldgen::GeneratorParams& gp, const HellParams& hp) {
    return gp.hellStart - hp.circles * std::max(1, gp.hellCircleThickness) - 1;
}

// ---- the lair ----------------------------------------------------------------

// The lair's centre (floor voxel under the boss): lairMinDistance..lairMaxDistance
// (XZ) from the origin, in a direction picked from the seed. Integer maths only,
// so every platform agrees. (Playtest 2026-12-15: straight under spawn made
// "dig down where you woke" the whole route; fortress signs now give the way.)
ivec3 lairCentreOf(u64 seed, const worldgen::GeneratorParams& gp, const HellParams& hp) {
    Rng rng{hashCombine(seed, kSaltLair)};
    const i64 lo = hp.lairMinDistance, hi = std::max(hp.lairMinDistance, hp.lairMaxDistance);
    const i32 r = static_cast<i32>(hi);
    i32 x = r, z = 0;
    for (u32 tries = 0; tries < 64; ++tries) {
        const i32 cx = rng.range(-r, r), cz = rng.range(-r, r);
        const i64 d2 = i64{cx} * cx + i64{cz} * cz;
        if (d2 >= lo * lo && d2 <= hi * hi) {
            x = cx;
            z = cz;
            break;
        }
    }
    return ivec3(x, abyssTopOf(gp, hp), z);
}

// The lair is planned round the origin, then moved to its centre.
Plan planLair(const Impl& im, const HellParams& hp, const worldgen::GeneratorParams& gp, ivec3 centre) {
    const i32 A = abyssTopOf(gp, hp); // floor (abyss stone)
    const i32 R = hp.lairRadius, H = hp.lairHeight;
    const ivec2 c(0, 0);
    const f32 r = static_cast<f32>(R);
    Plan p;
    p.info.origin = ivec3(0, A, 0);
    // Shell: walls and a domed roof of hell brick, then the hall inside.
    p.ring(c, -1.0f, r + 2.5f, A + 1, A + H + 2, im.brick);
    p.ring(c, -1.0f, r + 0.5f, A + 1, A + H, im.air);
    // A brick floor over the abyss stone, ringed by a lava channel (bridged at the gates).
    p.ring(c, -1.0f, r + 0.5f, A, A, im.floorBrick);
    p.ring(c, r - 7.0f, r - 5.5f, A, A, im.lava);
    // Eight pillars to hide behind from fireballs, each with a lantern facing in.
    for (u32 k = 0; k < 8; ++k) {
        const f32 a = static_cast<f32>(k) * 0.7853982f + 0.3926991f;
        const ivec3 base(static_cast<i32>(std::lround(std::cos(a) * r * 0.6f)), A + 1,
                         static_cast<i32>(std::lround(std::sin(a) * r * 0.6f)));
        p.add(base, base + ivec3(1, H - 1, 1), im.brick);
        p.add(base + ivec3(0, 4, 0), base + ivec3(1, 4, 1), im.lantern);
    }
    // Lanterns set flush into the floor (playtest 2026-12-15: the hall was nearly
    // pitch black away from the pillars): a 6 m grid inside the lava ring (off
    // the centre, where the boss stands on brick) and a
    // ring of them on the walkway between the lava and the wall.
    for (i32 gz = -4; gz <= 3; ++gz)
        for (i32 gx = -4; gx <= 3; ++gx) {
            const ivec3 at(gx * 6 + 3, A, gz * 6 + 3);
            if (glm::length(vec2(static_cast<f32>(at.x), static_cast<f32>(at.z))) <= r - 9.0f)
                p.add(at, at, im.lantern);
        }
    for (u32 k = 0; k < 32; ++k) {
        const f32 a = static_cast<f32>(k) * 0.19634954f; // 2 pi / 32
        const ivec3 at(static_cast<i32>(std::lround(std::cos(a) * (r - 2.5f))), A,
                       static_cast<i32>(std::lround(std::sin(a) * (r - 2.5f))));
        p.add(at, at, im.lantern);
    }
    // Gates: a corridor out of the hall on each side, 5 wide and 6 high, its
    // lava bridged, ending in a brick cap (dig through it to come in).
    for (u32 d = 0; d < 4; ++d) {
        const ivec3 dir = kDirs[d], lat = lateralOf(dir);
        const ivec3 from = dir * (R - 8), to = dir * (R + 12);
        p.add(dir * (R + 1) - lat * 3 + ivec3(0, A, 0), to + lat * 3 + ivec3(0, A + 7, 0), im.brick, Mode::Solid);
        p.add(from - lat * 2 + ivec3(0, A, 0), to + lat * 2 + ivec3(0, A, 0), im.floorBrick); // over the lava too
        p.add(dir * (R - 1) - lat * 2 + ivec3(0, A + 1, 0), to - dir + lat * 2 + ivec3(0, A + 6, 0), im.air);
        p.add(to - lat * 3 + ivec3(0, A, 0), to + lat * 3 + ivec3(0, A + 7, 0), im.brick); // the cap
        for (i32 s : {-3, 3}) // lanterns either side of the gate
            p.add(dir * (R - 1) + lat * s + ivec3(0, A + 4, 0), dir * (R - 1) + lat * s + ivec3(0, A + 4, 0),
                  im.lantern);
    }
    const ivec3 shift(centre.x, 0, centre.z);
    for (std::vector<Op>* list : {&p.ops, &p.last})
        for (Op& op : *list) {
            op.lo += shift;
            op.hi += shift;
            op.centre += ivec2(shift.x, shift.z);
        }
    p.info.origin += shift;
    p.info.lo += shift;
    p.info.hi += shift;
    return p;
}

// ---- fortresses --------------------------------------------------------------

std::optional<Plan> planFortress(const Impl& im, const HellParams& hp, const worldgen::GeneratorParams& gp,
                                 const worldgen::Generator& g, ivec3 cell) {
    // cell.y is the circle (1..circles).
    Rng rng{g.hashAt(cell, kSaltFortress)};
    if (!rng.chance(hp.fortressChance))
        return std::nullopt;
    const i32 F = hp.fortressCell, T = std::max(1, gp.hellCircleThickness);
    const i32 margin = 60;
    if (F < 2 * margin + 2)
        return std::nullopt;
    const i32 circleTop = gp.hellStart - 1 - (cell.y - 1) * T;
    const ivec3 c(cell.x * F + rng.range(margin, F - margin - 1), circleTop - rng.range(24, std::clamp(T - 40, 24, 56)),
                  cell.z * F + rng.range(margin, F - margin - 1));
    const ivec3 lair = lairCentreOf(g.seed().value, gp, hp);
    if (cell.y == hp.circles && std::abs(c.x - lair.x) < hp.lairKeepClear + margin &&
        std::abs(c.z - lair.z) < hp.lairKeepClear + margin)
        return std::nullopt;

    Plan p;
    p.info.origin = c;
    // The keep: 17 x 17, walls 9 high, a flat roof; four pillars inside with lanterns.
    constexpr i32 K = 8;
    p.add(c + ivec3(-K, 0, -K), c + ivec3(K, 10, K), im.brick);
    p.add(c + ivec3(-K + 1, 0, -K + 1), c + ivec3(K - 1, 0, K - 1), im.floorBrick);
    p.add(c + ivec3(-K + 1, 1, -K + 1), c + ivec3(K - 1, 9, K - 1), im.air);
    for (i32 sx : {-4, 4})
        for (i32 sz : {-4, 4}) {
            p.add(c + ivec3(sx, 1, sz), c + ivec3(sx, 9, sz), im.brick);
            p.add(c + ivec3(sx, 4, sz), c + ivec3(sx, 4, sz), im.lantern);
        }
    // Footings into whatever lies below the corners.
    for (i32 sx : {-K, K})
        for (i32 sz : {-K, K})
            p.add(c + ivec3(sx, -16, sz), c + ivec3(sx, -1, sz), im.brick, Mode::Air);

    // Bridges out of two to four sides, each through a gate in the wall.
    std::array<u32, 4> order{0, 1, 2, 3};
    for (u32 i = 3; i > 0; --i)
        std::swap(order[i], order[static_cast<u32>(rng.range(0, static_cast<i32>(i)))]);
    const u32 bridges = static_cast<u32>(rng.range(2, 4));
    struct Tower {
        ivec3 centre;
        ivec3 dir;
    };
    std::vector<Tower> towers;
    for (u32 n = 0; n < bridges; ++n) {
        const ivec3 d = kDirs[order[n]], lat = lateralOf(d);
        const i32 len = rng.range(20, 44);
        const ivec3 a = c + d * K, b = c + d * (K + len);
        p.add(a - lat * 2, b + lat * 2, im.floorBrick);                               // deck
        p.add(a - lat * 2 + ivec3(0, 1, 0), b - lat * 2 + ivec3(0, 1, 0), im.brick);   // parapets
        p.add(a + lat * 2 + ivec3(0, 1, 0), b + lat * 2 + ivec3(0, 1, 0), im.brick);
        p.add(a - lat + ivec3(0, 1, 0), b + lat + ivec3(0, 4, 0), im.air);            // walkway (and gate)
        p.add(a - lat * 2 + ivec3(0, 2, 0), b + lat * 2 + ivec3(0, 5, 0), im.brick, Mode::Solid); // lining in rock
        p.add(a - lat + ivec3(0, 2, 0), a + lat + ivec3(0, 4, 0), im.air);             // the gate itself
        for (i32 s = 6; s < len; s += 8) // support piers over the caverns
            for (i32 side : {-2, 2})
                p.add(c + d * (K + s) + lat * side + ivec3(0, -16, 0), c + d * (K + s) + lat * side + ivec3(0, -1, 0),
                      im.brick, Mode::Air);
        towers.push_back({c + d * (K + len + 4), d});
    }
    p.info.bridges = bridges;
    // A tower at the far end of each bridge: 9 x 9, a doorway toward the keep.
    for (const Tower& t : towers) {
        const ivec3 e = t.centre, lat = lateralOf(t.dir);
        p.add(e + ivec3(-4, 0, -4), e + ivec3(4, 8, 4), im.brick);
        p.add(e + ivec3(-3, 0, -3), e + ivec3(3, 0, 3), im.floorBrick);
        p.add(e + ivec3(-3, 1, -3), e + ivec3(3, 7, 3), im.air);
        p.add(e - t.dir * 4 - lat + ivec3(0, 1, 0), e - t.dir * 4 + lat + ivec3(0, 4, 0), im.air);
        p.add(e + lat * 3 + ivec3(0, 5, 0), e + lat * 3 + ivec3(0, 5, 0), im.lantern);
        for (i32 sx : {-4, 4})
            for (i32 sz : {-4, 4})
                p.add(e + ivec3(sx, -16, sz), e + ivec3(sx, -1, sz), im.brick, Mode::Air);
        if (im.chest.a != kInvalidBlock && rng.chance(0.55f)) {
            const ivec3 at = e + t.dir * 2 + ivec3(0, 1, 0);
            p.place(at, im.chest);
            p.info.chests.push_back({at, "fortress_tower_chest"});
        } else {
            const BlockId sp = rng.chance(0.3f) ? im.spawnerCinder : im.spawnerImp;
            if (sp != kInvalidBlock) {
                p.place(e + ivec3(0, 1, 0), Mat{sp});
                p.info.spawners.push_back(e + ivec3(0, 1, 0));
            }
        }
    }
    // The keep's own spawner, one or two chests in the back corners and the sign.
    if (im.spawnerCinder != kInvalidBlock) {
        p.place(c + ivec3(0, 1, 0), Mat{im.spawnerCinder});
        p.info.spawners.push_back(c + ivec3(0, 1, 0));
    }
    if (im.chest.a != kInvalidBlock) {
        const u32 chests = rng.chance(0.5f) ? 2u : 1u;
        for (u32 i = 0; i < chests; ++i) {
            const ivec3 at = c + ivec3(i == 0 ? -K + 1 : K - 1, 1, -K + 1);
            p.place(at, im.chest);
            p.info.chests.push_back({at, "fortress_chest"});
        }
    }
    if (im.sign != kInvalidBlock) {
        const ivec3 at = c + ivec3(0, 1, -K + 2);
        p.place(at, Mat{im.sign});
        world::SignText t;
        t.voxel = at;
        t.lines = {"THE HOLLOW KING", "sleeps below,", std::format("X {}  Z {}", lair.x, lair.z),
                   std::format("Y {}", lair.y + 1)};
        p.info.signs.push_back(t);
    }
    return p;
}

} // namespace

// ---- pass --------------------------------------------------------------------

HellPass::HellPass(const world::BlockRegistry& registry, const HellParams& params)
    : m_params(params), m_impl(std::make_unique<Impl>()) {
    Impl& im = *m_impl;
    im.registry = &registry;
    const BlockId hellrock = im.find("hellrock", im.find("stone", world::kAir));
    const BlockId brick = im.find("hell_brick", hellrock);
    im.air = Mat{world::kAir};
    im.brick = Mat{brick, im.find("cracked_hell_brick", brick), 18};
    im.floorBrick = Mat{brick, im.find("cracked_hell_brick", brick), 8};
    im.lantern = Mat{im.find("hell_lantern", brick)};
    im.abyss = Mat{im.find("abyss_stone", im.find("obsidian", hellrock))};
    im.lava = Mat{im.find("lava", brick)};
    im.chest = Mat{im.find("chest")};
    im.spawnerCinder = im.find("spawner_cinder_knight");
    im.spawnerImp = im.find("spawner_ash_imp");
    if (std::optional<BlockId> family = registry.find("blackwood_sign"))
        im.sign = world::shapedVariant(registry, *family, world::Facing::South, false);
}

HellPass::~HellPass() = default;

i32 HellPass::abyssTop(const worldgen::GeneratorParams& gp) const { return abyssTopOf(gp, m_params); }

sim::BossLair HellPass::lair(worldgen::Seed seed, const worldgen::GeneratorParams& gp) const {
    sim::BossLair l;
    l.centre = lairCentreOf(seed.value, gp, m_params);
    l.radius = static_cast<f32>(m_params.lairRadius);
    l.height = static_cast<f32>(m_params.lairHeight);
    return l;
}

std::pair<ivec3, ivec3> HellPass::lairBounds(worldgen::Seed seed, const worldgen::GeneratorParams& gp) const {
    const Plan p = planLair(*m_impl, m_params, gp, lairCentreOf(seed.value, gp, m_params));
    return {p.info.lo, p.info.hi};
}

void HellPass::plansIn(const worldgen::Generator& g, ivec3 lo, ivec3 hi, std::vector<Plan>& out) const {
    const worldgen::GeneratorParams& gp = g.params();
    const i32 A = abyssTop(gp);
    // The lair: only chunks near the bottom round its centre.
    {
        const ivec3 L = lairCentreOf(g.seed().value, gp, m_params);
        const i32 reach = m_params.lairRadius + 16;
        if (lo.x <= L.x + reach && hi.x >= L.x - reach && lo.z <= L.z + reach && hi.z >= L.z - reach &&
            lo.y <= A + m_params.lairHeight + 4 && hi.y >= A) {
            Plan p = planLair(*m_impl, m_params, gp, L);
            if (overlaps(p.info.lo, p.info.hi, lo, hi))
                out.push_back(std::move(p));
        }
    }
    if (!m_params.fortresses)
        return;
    const i32 T = std::max(1, gp.hellCircleThickness);
    if (hi.y < A || lo.y > gp.hellStart)
        return;
    // A fortress in circle k lies between 72 and 14 metres below the circle's
    // top (keep floor 24..56 m down, footings 16 m under it, walls 10 above).
    const i32 c0 = std::max(1, 1 + floorDiv(gp.hellStart - 1 - (hi.y + 80), T));
    const i32 c1 = std::min(m_params.circles, 1 + floorDiv(gp.hellStart - 1 - std::max(lo.y, A + 1), T));
    const i32 F = m_params.fortressCell;
    // Fortresses reach about 60 m from their keep, inside their cell.
    for (i32 circle = c0; circle <= c1; ++circle)
        for (i32 cz = floorDiv(lo.z, F); cz <= floorDiv(hi.z, F); ++cz)
            for (i32 cx = floorDiv(lo.x, F); cx <= floorDiv(hi.x, F); ++cx)
                if (std::optional<Plan> p = planFortress(*m_impl, m_params, gp, g, ivec3(cx, circle, cz)))
                    if (overlaps(p->info.lo, p->info.hi, lo, hi))
                        out.push_back(std::move(*p));
}

std::vector<FortressInfo> HellPass::fortressesIn(const worldgen::Generator& g, ivec3 lo, ivec3 hi) const {
    std::vector<Plan> plans;
    plansIn(g, lo, hi, plans);
    std::vector<FortressInfo> out;
    for (Plan& p : plans)
        if (p.info.bridges > 0)
            out.push_back(std::move(p.info));
    return out;
}

void HellPass::apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const ivec3 o = coord.origin();
    constexpr i32 S = world::kChunkSize;
    const i32 A = abyssTop(g.params());
    const BlockId abyss = m_impl->abyss.a;
    // Hell's floor: abyss stone in every voxel at or below A.
    if (o.y + S - 1 <= A) {
        chunk.fill(abyss);
        const ivec3 L = lairCentreOf(g.seed().value, g.params(), m_params);
        constexpr i32 kNear = 2 * S; // past everything the lair writes
        if (o.x + S - 1 < L.x - kNear || o.x > L.x + kNear || o.z + S - 1 < L.z - kNear || o.z > L.z + kNear)
            return; // nothing else this deep away from the lair
    } else if (o.y <= A) {
        for (i32 y = o.y; y <= A; ++y)
            for (i32 z = 0; z < S; ++z)
                for (i32 x = 0; x < S; ++x)
                    chunk.set(ivec3(x, y - o.y, z), abyss);
    }
    const ivec3 clo = o, chi = o + ivec3(S - 1);
    std::vector<Plan> plans;
    plansIn(g, clo, chi, plans);
    if (plans.empty())
        return;
    const Impl& im = *m_impl;
    const u64 seed = g.hashAt(ivec3(0), kSaltVoxel);
    for (bool lastPass : {false, true})
        for (const Plan& p : plans)
            for (const Op& op : lastPass ? p.last : p.ops) {
                if (!overlaps(op.lo, op.hi, clo, chi))
                    continue;
                const ivec3 a = glm::max(op.lo, clo), b = glm::min(op.hi, chi);
                for (i32 y = a.y; y <= b.y; ++y)
                    for (i32 z = a.z; z <= b.z; ++z)
                        for (i32 x = a.x; x <= b.x; ++x) {
                            if (op.shape != Shape::Box) {
                                const f32 dx = static_cast<f32>(x - op.centre.x), dz = static_cast<f32>(z - op.centre.y);
                                const f32 d2 = dx * dx + dz * dz;
                                if (d2 > op.rmax2 || (op.shape == Shape::Ring && d2 <= op.rmin2))
                                    continue;
                            }
                            const ivec3 local = ivec3(x, y, z) - o;
                            if (op.mode != Mode::Set) {
                                const BlockId was = chunk.get(local);
                                if (op.mode == Mode::Solid ? was == world::kAir : im.solid(was))
                                    continue;
                            }
                            chunk.set(local, op.mat.pick(hashCombine(seed, hashIvec3(x, y, z))));
                        }
            }
}

void HellPass::chestsInChunk(const worldgen::Generator& g, world::ChunkCoord coord,
                             std::vector<sim::GeneratedChest>& out) const {
    const ivec3 o = coord.origin();
    std::vector<Plan> plans;
    plansIn(g, o, o + ivec3(world::kChunkSize - 1), plans);
    for (const Plan& p : plans)
        for (const sim::GeneratedChest& c : p.info.chests)
            if (world::chunkOf(c.voxel) == coord)
                out.push_back(c);
}

void HellPass::signsInChunk(const worldgen::Generator& g, world::ChunkCoord coord,
                            std::vector<world::SignText>& out) const {
    const ivec3 o = coord.origin();
    std::vector<Plan> plans;
    plansIn(g, o, o + ivec3(world::kChunkSize - 1), plans);
    for (const Plan& p : plans)
        for (const world::SignText& s : p.info.signs)
            if (world::chunkOf(s.voxel) == coord)
                out.push_back(s);
}

sim::GeneratedChestSource combineChestSources(sim::GeneratedChestSource a, sim::GeneratedChestSource b) {
    if (!a)
        return b;
    if (!b)
        return a;
    return [a = std::move(a), b = std::move(b)](const worldgen::Generator& g, world::ChunkCoord c,
                                                std::vector<sim::GeneratedChest>& out) {
        a(g, c, out);
        b(g, c, out);
    };
}

SignSource combineSignSources(SignSource a, SignSource b) {
    if (!a)
        return b;
    if (!b)
        return a;
    return [a = std::move(a), b = std::move(b)](const worldgen::Generator& g, world::ChunkCoord c,
                                                std::vector<world::SignText>& out) {
        a(g, c, out);
        b(g, c, out);
    };
}

sim::GeneratedChestSource hellChestSource(std::shared_ptr<const HellPass> hell) {
    return [h = std::move(hell)](const worldgen::Generator& g, world::ChunkCoord c,
                                 std::vector<sim::GeneratedChest>& out) { h->chestsInChunk(g, c, out); };
}

SignSource hellSignSource(std::shared_ptr<const HellPass> hell) {
    return [h = std::move(hell)](const worldgen::Generator& g, world::ChunkCoord c,
                                 std::vector<world::SignText>& out) { h->signsInChunk(g, c, out); };
}

std::vector<sim::SpawnerRule> hellSpawnerRules(const world::BlockRegistry& registry) {
    std::vector<sim::SpawnerRule> rules;
    for (const char* creature : {"gloomling", "bone_knight", "ash_imp", "cinder_knight"})
        if (std::optional<BlockId> b = registry.find(std::string("spawner_") + creature))
            rules.push_back({*b, creature});
    return rules;
}

} // namespace dc::game
