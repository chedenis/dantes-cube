#include "discoveries.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <mutex>
#include <string>
#include <utility>

#include "dc/core/hash.hpp"
#include "dc/items/effects.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/coords.hpp"
#include "dc/world/world.hpp"
#include "structures.hpp"
#include "towns.hpp"

namespace dc::game {

using world::BlockId;
using world::kInvalidBlock;

namespace {

constexpr u64 kSaltSurface = 0x446973635375726Full; // "DiscSurf"
constexpr u64 kSaltGeode = 0x4469736347656F64ull;   // "DiscGeod"
constexpr u64 kSaltShallow = 0x4469736353686C77ull; // "DiscShlw"
constexpr u64 kSaltDeep = 0x4469736344656570ull;    // "DiscDeep"
constexpr u64 kSaltHell = 0x4469736348656C6Cull;    // "DiscHell"
constexpr u64 kSaltVoxel = 0x446973635678656Cull;   // per-voxel material mix

struct Rng {
    u64 s;
    u64 next() {
        s += 0x9E3779B97F4A7C15ull;
        return mix64(s);
    }
    i32 range(i32 lo, i32 hi) { return lo + static_cast<i32>(next() % static_cast<u64>(hi - lo + 1)); }
    f32 unit() { return static_cast<f32>(next() >> 40) * (1.0f / 16777216.0f); }
    f32 uniform(f32 lo, f32 hi) { return lo + (hi - lo) * unit(); }
    bool chance(f32 p) { return unit() < p; }
};

i32 floorDiv(i32 a, i32 b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }

bool overlaps(ivec3 alo, ivec3 ahi, ivec3 blo, ivec3 bhi) {
    return alo.x <= bhi.x && ahi.x >= blo.x && alo.y <= bhi.y && ahi.y >= blo.y && alo.z <= bhi.z &&
           ahi.z >= blo.z;
}

// The world a cached site or plan belongs to: seed and terrain shape (tests
// share one pass between generators).
u64 worldKey(const worldgen::Generator& g) {
    const worldgen::GeneratorParams& p = g.params();
    u64 h = hashCombine(g.seed().value, hashIvec3(p.seaLevel, p.surfaceAmplitude, p.mountainHeight));
    h = hashCombine(h, hashIvec3(p.deepStart, p.hellStart, p.hellCircleThickness));
    h = hashCombine(h, hashIvec3(p.biomes ? 1 : 0, static_cast<i32>(p.biomeScale * 1000.0f), p.spawnMeadowRadius));
    return hashCombine(h, static_cast<u64>(static_cast<i64>(p.lakeDensity * 1000.0f)));
}

f32 unitHash(u64 h) { return static_cast<f32>(h >> 40) * (1.0f / 16777216.0f); }

struct Names {
    DiscoveryKind kind;
    const char* id;
    const char* display;
};
constexpr std::array<Names, kDiscoveryKindCount> kNames{{
    {DiscoveryKind::CandyMeadow, "candy_meadow", "Candy Meadow"},
    {DiscoveryKind::PaintedMesa, "painted_mesa", "Painted Mesa"},
    {DiscoveryKind::AutumnHollow, "autumn_hollow", "Autumn Hollow"},
    {DiscoveryKind::GlassDunes, "glass_dunes", "Glass Dunes"},
    {DiscoveryKind::RainbowFalls, "rainbow_falls", "Rainbow Falls"},
    {DiscoveryKind::GeodePocket, "geode", "Geode"},
    {DiscoveryKind::GlowshroomGrotto, "glowshroom_grotto", "Glowshroom Grotto"},
    {DiscoveryKind::CrystalIceCave, "crystal_ice_cave", "Crystal Ice Cave"},
    {DiscoveryKind::VerdigrisVault, "verdigris_vault", "Verdigris Vault"},
    {DiscoveryKind::InkGarden, "ink_garden", "Ink Garden"},
    {DiscoveryKind::BoneOrchard, "bone_orchard", "Bone Orchard"},
    {DiscoveryKind::ObsidianGlassworks, "obsidian_glassworks", "Obsidian Glassworks"},
    {DiscoveryKind::SulfurFlats, "sulfur_flats", "Sulfur Flats"},
}};

bool isSurface(DiscoveryKind k) { return k <= DiscoveryKind::RainbowFalls; }

} // namespace

std::string_view toString(DiscoveryKind kind) {
    return kind < DiscoveryKind::Count ? kNames[static_cast<usize>(kind)].id : "?";
}
std::string_view displayName(DiscoveryKind kind) {
    return kind < DiscoveryKind::Count ? kNames[static_cast<usize>(kind)].display : "?";
}
std::optional<DiscoveryKind> parseDiscoveryKind(std::string_view name) {
    for (const Names& n : kNames)
        if (name == n.id)
            return n.kind;
    return std::nullopt;
}

// ---- plans --------------------------------------------------------------------

namespace {

// Block a, or b / c for a share of voxels (picked by a hash of the voxel).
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
    bool mixed() const { return b != kInvalidBlock || c != kInvalidBlock; }
};

enum class Mode : u8 {
    Set,   // always
    Rock,  // only over blocks that are not air or fluid (shells keep cave openings)
    Open,  // only over blocks that are not solid (air, fluids, plants)
};

struct Op {
    ivec3 lo{0}, hi{0};
    Mat mat;
    Mode mode = Mode::Set;
    bool ellipsoid = false;   // only voxels inside the ellipsoid inscribed in [lo, hi] (centre and radii below)
    vec3 centre{0.0f}, radii{1.0f};
    bool inside(ivec3 p) const {
        if (!ellipsoid)
            return true;
        const vec3 d = (vec3(p) - centre) / radii;
        return glm::dot(d, d) <= 1.0f;
    }
};

} // namespace

struct DiscoveryPass::Site {
    DiscoveryKind kind = DiscoveryKind::CandyMeadow;
    u64 key = 0;              // unique per site (cache key, "already found")
    u64 seed = 0;             // drives the plan
    ivec3 centre{0};
    i32 radius = 0;
    ivec3 lo{0}, hi{0};       // inclusive bounds of everything the plan may write
    ivec3 dir{0};             // Rainbow Falls: downhill direction (unit X or Z, or diagonal)
    i32 height = 0;           // cavern air height; mesa height
};

struct DiscoveryPass::Plan {
    DiscoveryInfo info;
    std::vector<Op> ops;

    void add(ivec3 a, ivec3 b, Mat m, Mode mode = Mode::Set) {
        if (m.a == kInvalidBlock)
            return;
        const ivec3 lo = glm::min(a, b), hi = glm::max(a, b);
        grow(lo, hi);
        ops.push_back({lo, hi, m, mode});
    }
    void set(ivec3 p, Mat m, Mode mode = Mode::Set) { add(p, p, m, mode); }
    void column(ivec3 p, i32 y0, i32 y1, Mat m, Mode mode = Mode::Set) {
        if (y1 >= y0)
            add(ivec3(p.x, y0, p.z), ivec3(p.x, y1, p.z), m, mode);
    }
    // Every voxel whose centre lies inside the ellipsoid (optionally cut to y in [yMin, yMax]).
    void ellipsoid(vec3 c, vec3 r, Mat m, Mode mode = Mode::Set, i32 yMin = -(1 << 29), i32 yMax = 1 << 29) {
        if (m.a == kInvalidBlock)
            return;
        ivec3 lo = ivec3(glm::floor(c - r)), hi = ivec3(glm::ceil(c + r));
        lo.y = std::max(lo.y, yMin);
        hi.y = std::min(hi.y, yMax);
        if (hi.y < lo.y)
            return;
        grow(lo, hi);
        Op op{lo, hi, m, mode};
        op.ellipsoid = true;
        op.centre = c;
        op.radii = r;
        ops.push_back(op);
    }
    void grow(ivec3 lo, ivec3 hi) {
        if (!bounded) {
            info.lo = lo;
            info.hi = hi;
            bounded = true;
        } else {
            info.lo = glm::min(info.lo, lo);
            info.hi = glm::max(info.hi, hi);
        }
    }
    bool bounded = false;
};

struct DiscoveryPass::Impl {
    const world::BlockRegistry* registry = nullptr;
    std::shared_ptr<const TownPass> towns;
    std::shared_ptr<const StructurePass> structures;

    // Existing blocks.
    BlockId air = world::kAir, stone = kInvalidBlock, dirt = kInvalidBlock, grass = kInvalidBlock, water = kInvalidBlock,
            lava = kInvalidBlock, sand = kInvalidBlock, deepstone = kInvalidBlock, hellrock = kInvalidBlock,
            obsidian = kInvalidBlock, ash = kInvalidBlock, bone = kInvalidBlock, brimstone = kInvalidBlock,
            snow = kInvalidBlock, podzol = kInvalidBlock, redSand = kInvalidBlock, terracotta = kInvalidBlock,
            orangeTerracotta = kInvalidBlock, whiteTerracotta = kInvalidBlock, brownTerracotta = kInvalidBlock,
            oakLog = kInvalidBlock, birchLog = kInvalidBlock, pinkPetals = kInvalidBlock, allium = kInvalidBlock,
            fern = kInvalidBlock, dryGrass = kInvalidBlock, deadBush = kInvalidBlock, pumpkin = kInvalidBlock,
            jadeOre = kInvalidBlock, copperOre = kInvalidBlock, copperLantern = kInvalidBlock, chest = kInvalidBlock;
    // The areas' own blocks (game::registerDiscoveryBlocks).
    BlockId candyGrass = kInvalidBlock, mintGrass = kInvalidBlock, stripedMushroom = kInvalidBlock,
            candyCap = kInvalidBlock, stem = kInvalidBlock, sugarCrystal = kInvalidBlock,
            lavenderTerracotta = kInvalidBlock, turquoiseTerracotta = kInvalidBlock, redLeaves = kInvalidBlock,
            goldLeaves = kInvalidBlock, copperLeaves = kInvalidBlock, leafLitter = kInvalidBlock,
            sunsetSand = kInvalidBlock, roseGlass = kInvalidBlock, amberGlass = kInvalidBlock,
            violetGlass = kInvalidBlock, travertine = kInvalidBlock, travertineAqua = kInvalidBlock,
            travertineYellow = kInvalidBlock, travertineRust = kInvalidBlock, calcite = kInvalidBlock,
            amethyst = kInvalidBlock, citrine = kInvalidBlock, roseQuartz = kInvalidBlock,
            amethystCluster = kInvalidBlock, citrineCluster = kInvalidBlock, roseQuartzCluster = kInvalidBlock,
            glowMycelium = kInvalidBlock, glowshroomBlue = kInvalidBlock, glowshroomMagenta = kInvalidBlock,
            capBlue = kInvalidBlock, capMagenta = kInvalidBlock, packedIce = kInvalidBlock, bubbleIce = kInvalidBlock,
            icicle = kInvalidBlock, verdigrisBricks = kInvalidBlock, cutVerdigris = kInvalidBlock,
            verdigrisBlock = kInvalidBlock, inkstone = kInvalidBlock, inkVine = kInvalidBlock, inkPool = kInvalidBlock,
            glowMoss = kInvalidBlock, obsidianGlass = kInvalidBlock, moltenGlass = kInvalidBlock,
            sulfurCrust = kInvalidBlock, sulfurVent = kInvalidBlock;

    BlockId find(std::string_view name, BlockId fallback = kInvalidBlock) const {
        return registry->find(name).value_or(fallback);
    }
    bool solid(BlockId b) const { return b < registry->size() && registry->info(b).solid; }
    bool fluid(BlockId b) const { return b < registry->size() && registry->info(b).fluid != world::Fluid::None; }

    // Plans are rebuilt for every chunk an area touches: keep the last few.
    mutable std::mutex cacheMutex;
    mutable std::unordered_map<u64, std::shared_ptr<const Plan>> cache;
    // Site choice per cell (height samples, biome, towns): asked for by every chunk nearby.
    mutable std::mutex siteMutex;
    mutable std::unordered_map<u64, std::optional<Site>> sites;
    template <class Fn>
    std::optional<Site> memo(u64 key, Fn&& fn) const {
        {
            const std::lock_guard lock(siteMutex);
            if (auto it = sites.find(key); it != sites.end())
                return it->second;
        }
        std::optional<Site> s = fn();
        const std::lock_guard lock(siteMutex);
        if (sites.size() >= 8192)
            sites.clear();
        sites.emplace(key, s);
        return s;
    }
};

namespace {

using Site = DiscoveryPass::Site;
using Plan = DiscoveryPass::Plan;
using Impl = DiscoveryPass::Impl;

// Smooth-ish pattern in -3..3 for patches (candy/mint, autumn podzol, ...).
f32 wobble(i32 x, i32 z, u64 seed) {
    const f32 a = static_cast<f32>(seed & 0xFFFF) * 0.0001f, b = static_cast<f32>((seed >> 16) & 0xFFFF) * 0.0001f;
    const f32 fx = static_cast<f32>(x), fz = static_cast<f32>(z);
    return std::sin(fx * 0.21f + a) + std::sin(fz * 0.17f + b) + std::sin((fx + fz) * 0.11f + a * 2.0f);
}

// A ragged disc edge: radius scale at angle of (dx, dz), 0.82..1.0.
f32 edgeScale(i32 dx, i32 dz, u64 seed) {
    const f32 ang = std::atan2(static_cast<f32>(dz), static_cast<f32>(dx));
    const f32 p = static_cast<f32>(seed & 0xFFF) * 0.01f;
    return 0.91f + 0.06f * std::sin(3.0f * ang + p) + 0.03f * std::sin(7.0f * ang + p * 1.7f);
}

u64 voxelHash(u64 seed, ivec3 p) { return hashCombine(seed, hashIvec3(p.x, p.y, p.z)); }

bool nearTown(const Impl& im, const DiscoveryParams& prm, const worldgen::Generator& g, ivec3 c, i32 radius) {
    if (!im.towns)
        return false;
    for (const TownInfo& t : im.towns->townsNear(g, ivec2(c.x, c.z), radius + 400)) {
        const i32 keep = t.radius + t.blend + prm.townMargin + radius;
        const i32 dx = t.centre.x - c.x, dz = t.centre.z - c.z;
        if (dx * dx + dz * dz < keep * keep)
            return true;
    }
    return false;
}

bool nearRuin(const Impl& im, const worldgen::Generator& g, ivec3 c, i32 radius) {
    if (!im.structures)
        return false;
    for (const ivec3& d : im.structures->ruinDiscs(g, ivec2(c.x - radius, c.z - radius), ivec2(c.x + radius, c.z + radius))) {
        const i32 keep = d.z + radius + 4;
        const i32 dx = d.x - c.x, dz = d.y - c.z;
        if (dx * dx + dz * dz < keep * keep)
            return true;
    }
    return false;
}

// ---- site choice (cheap: a few height samples) -----------------------------------

// One try at a surface area in `cell` (rng picks the spot).
std::optional<Site> trySurfaceSite(const Impl& im, const DiscoveryParams& prm, const worldgen::Generator& g, ivec2 cell,
                                   Rng& rng) {
    const i32 S = prm.surfaceCell, margin = 56;
    Site s;
    s.seed = rng.next();
    s.key = hashCombine(kSaltSurface, hashIvec3(cell.x, 0, cell.y));
    ivec3 c(cell.x * S + rng.range(margin, S - margin - 1), 0, cell.y * S + rng.range(margin, S - margin - 1));
    if (c.x * c.x + c.z * c.z < prm.spawnClear * prm.spawnClear)
        return std::nullopt;
    const worldgen::GeneratorParams& gp = g.params();
    c.y = g.surfaceHeight(c.x, c.z);
    if (c.y <= gp.seaLevel + 2)
        return std::nullopt;
    using worldgen::Biome;
    const Biome biome = g.biomeAt(c.x, c.z, c.y);
    const f32 roll = rng.unit();
    DiscoveryKind kind;
    switch (biome) {
    case Biome::Meadow:
    case Biome::FlowerField:
    case Biome::CherryGrove: kind = roll < 0.65f ? DiscoveryKind::CandyMeadow : DiscoveryKind::RainbowFalls; break;
    case Biome::Forest:
    case Biome::BirchForest:
    case Biome::DarkForest:
    case Biome::Taiga: kind = roll < 0.7f ? DiscoveryKind::AutumnHollow : DiscoveryKind::RainbowFalls; break;
    case Biome::Desert: kind = roll < 0.65f ? DiscoveryKind::GlassDunes : DiscoveryKind::PaintedMesa; break;
    case Biome::Badlands: kind = roll < 0.7f ? DiscoveryKind::PaintedMesa : DiscoveryKind::GlassDunes; break;
    case Biome::Savanna: kind = roll < 0.6f ? DiscoveryKind::PaintedMesa : DiscoveryKind::RainbowFalls; break;
    case Biome::Jungle:
    case Biome::SnowyPlains: kind = DiscoveryKind::RainbowFalls; break;
    default: return std::nullopt; // oceans, beaches, swamps, peaks
    }
    s.kind = kind;
    switch (kind) {
    case DiscoveryKind::CandyMeadow: s.radius = rng.range(18, 26); break;
    case DiscoveryKind::PaintedMesa: s.radius = 32; break; // butte plus its pools
    case DiscoveryKind::AutumnHollow: s.radius = rng.range(22, 30); break;
    case DiscoveryKind::GlassDunes: s.radius = rng.range(24, 32); break;
    case DiscoveryKind::RainbowFalls: s.radius = 64; break; // terraces run up to ~60 m downhill
    default: break;
    }
    // Dry, not too rough ground (falls want a slope: checked below).
    const bool falls = kind == DiscoveryKind::RainbowFalls;
    const f32 sampleR = falls ? 32.0f : static_cast<f32>(s.radius);
    i32 lo = c.y, hi = c.y;
    std::array<i32, 8> rim{};
    for (u32 i = 0; i < 8; ++i) {
        const f32 a = static_cast<f32>(i) * 0.785398f;
        const i32 x = c.x + static_cast<i32>(std::lround(std::cos(a) * sampleR));
        const i32 z = c.z + static_cast<i32>(std::lround(std::sin(a) * sampleR));
        rim[i] = g.surfaceHeight(x, z);
        lo = std::min(lo, rim[i]);
        hi = std::max(hi, rim[i]);
    }
    if (lo <= gp.seaLevel + 1)
        return std::nullopt;
    if (falls) {
        // The terraces run down the steepest side: at least 6 m of drop over the radius.
        u32 best = 0;
        for (u32 i = 1; i < 8; ++i)
            if (rim[i] < rim[best])
                best = i;
        if (c.y - rim[best] < 6)
            return std::nullopt;
        const f32 a = static_cast<f32>(best) * 0.785398f;
        s.dir = ivec3(static_cast<i32>(std::lround(std::cos(a))), 0, static_cast<i32>(std::lround(std::sin(a))));
    } else if (hi - lo > 14) {
        return std::nullopt;
    }
    if (g.nearWaterFeature(c.x, c.z, s.radius + 6)) return std::nullopt;
    if (nearTown(im, prm, g, c, s.radius)) return std::nullopt;
    if (nearRuin(im, g, c, s.radius))
        return std::nullopt;
    s.centre = c;
    s.height = kind == DiscoveryKind::PaintedMesa ? rng.range(12, 20) : 0;
    const i32 up = kind == DiscoveryKind::PaintedMesa ? s.height + 18 : 24; // the butte stands on its highest ground
    s.lo = ivec3(c.x - s.radius - 2, std::min(lo, c.y) - (falls ? 28 : 12), c.z - s.radius - 2);
    s.hi = ivec3(c.x + s.radius + 2, std::max(hi, c.y) + up, c.z + s.radius + 2);
    return s;
}

std::optional<Site> surfaceSite(const Impl& im, const DiscoveryParams& prm, const worldgen::Generator& g, ivec2 cell) {
    Rng rng{g.hashAt(ivec3(cell.x, 7, cell.y), kSaltSurface)};
    if (!rng.chance(prm.surfaceChance))
        return std::nullopt;
    // Half the world is sea and much of the land is rough: a few spots per cell.
    for (i32 attempt = 0; attempt < 6; ++attempt)
        if (std::optional<Site> s = trySurfaceSite(im, prm, g, cell, rng))
            return s;
    return std::nullopt;
}

// Cavern sites: centre is the floor centre; radius XZ, height of air.
Site cavernSite(DiscoveryKind kind, u64 key, Rng& rng, ivec3 floor, i32 radius, i32 height) {
    Site s;
    s.kind = kind;
    s.key = key;
    s.seed = rng.next();
    s.centre = floor;
    s.radius = radius;
    s.height = height;
    s.lo = floor - ivec3(radius + 4, 4, radius + 4);
    s.hi = floor + ivec3(radius + 4, height + 4, radius + 4);
    return s;
}

std::optional<Site> geodeSite(const DiscoveryParams& prm, const worldgen::Generator& g, ivec3 cell) {
    Rng rng{g.hashAt(cell, kSaltGeode)};
    if (!rng.chance(prm.geodeChance))
        return std::nullopt;
    const i32 S = prm.geodeCell, V = prm.geodeLayer;
    const ivec3 c(cell.x * S + rng.range(10, S - 11), cell.y * V + rng.range(8, V - 9), cell.z * S + rng.range(10, S - 11));
    if (g.stratumAt(c.y) != worldgen::Stratum::Stone || c.y < g.params().deepStart + 10)
        return std::nullopt;
    if (c.y + 12 > g.surfaceHeight(c.x, c.z) - 8)
        return std::nullopt;
    Site s;
    s.kind = DiscoveryKind::GeodePocket;
    s.key = hashCombine(kSaltGeode, hashIvec3(cell.x, cell.y, cell.z));
    s.seed = rng.next();
    s.centre = c;
    s.radius = rng.range(3, 5);
    s.lo = c - ivec3(s.radius + 3);
    s.hi = c + ivec3(s.radius + 3);
    return s;
}

std::optional<Site> shallowSite(const DiscoveryParams& prm, const worldgen::Generator& g, ivec2 cell) {
    Rng rng{g.hashAt(ivec3(cell.x, 3, cell.y), kSaltShallow)};
    if (!rng.chance(prm.shallowChance))
        return std::nullopt;
    const i32 S = prm.shallowCell, margin = 40;
    ivec3 c(cell.x * S + rng.range(margin, S - margin - 1), 0, cell.y * S + rng.range(margin, S - margin - 1));
    const i32 ground = g.surfaceHeight(c.x, c.z);
    // Cold ground above: mostly ice caves; elsewhere mostly glowshroom grottos.
    const bool cold = g.climateAt(c.x, c.z).temperature < -0.25f;
    const DiscoveryKind kind = rng.chance(cold ? 0.8f : 0.2f) ? DiscoveryKind::CrystalIceCave
                                                                : DiscoveryKind::GlowshroomGrotto;
    const i32 radius = kind == DiscoveryKind::CrystalIceCave ? rng.range(16, 22) : rng.range(18, 26);
    const i32 height = kind == DiscoveryKind::CrystalIceCave ? rng.range(9, 12) : rng.range(10, 13);
    c.y = std::min(ground - height - 16, g.params().seaLevel - 28) - rng.range(0, 60);
    if (g.stratumAt(c.y) != worldgen::Stratum::Stone || c.y < g.params().deepStart + 6)
        return std::nullopt;
    return cavernSite(kind, hashCombine(kSaltShallow, hashIvec3(cell.x, 0, cell.y)), rng, c, radius, height);
}

std::optional<Site> deepSite(const DiscoveryParams& prm, const worldgen::Generator& g, ivec2 cell) {
    Rng rng{g.hashAt(ivec3(cell.x, 5, cell.y), kSaltDeep)};
    if (!rng.chance(prm.deepChance))
        return std::nullopt;
    const i32 S = prm.deepCell, margin = 40;
    ivec3 c(cell.x * S + rng.range(margin, S - margin - 1), 0, cell.y * S + rng.range(margin, S - margin - 1));
    const worldgen::GeneratorParams& gp = g.params();
    static constexpr std::array<DiscoveryKind, 3> kKinds{DiscoveryKind::VerdigrisVault, DiscoveryKind::InkGarden,
                                                         DiscoveryKind::BoneOrchard};
    const DiscoveryKind kind = kKinds[static_cast<usize>(rng.range(0, 2))];
    const i32 radius = kind == DiscoveryKind::VerdigrisVault ? rng.range(16, 20) : rng.range(18, 25);
    const i32 height = rng.range(10, 13);
    c.y = rng.range(gp.hellStart + 48, gp.deepStart - 32);
    if (g.stratumAt(c.y) != worldgen::Stratum::Deep || g.stratumAt(c.y + height + 3) != worldgen::Stratum::Deep)
        return std::nullopt;
    return cavernSite(kind, hashCombine(kSaltDeep, hashIvec3(cell.x, 0, cell.y)), rng, c, radius, height);
}

std::optional<Site> hellSite(const DiscoveryParams& prm, const worldgen::Generator& g, ivec2 cell, i32 circle) {
    Rng rng{g.hashAt(ivec3(cell.x, circle, cell.y), kSaltHell)};
    if (!rng.chance(prm.hellChance))
        return std::nullopt;
    const i32 S = prm.hellCell, margin = 48;
    const worldgen::GeneratorParams& gp = g.params();
    const i32 top = gp.hellStart - (circle - 1) * gp.hellCircleThickness;
    ivec3 c(cell.x * S + rng.range(margin, S - margin - 1), 0, cell.y * S + rng.range(margin, S - margin - 1));
    const i32 height = rng.range(11, 15);
    c.y = top - rng.range(24, std::max(25, gp.hellCircleThickness - height - 16));
    const DiscoveryKind kind = rng.chance(0.5f) ? DiscoveryKind::ObsidianGlassworks : DiscoveryKind::SulfurFlats;
    return cavernSite(kind, hashCombine(kSaltHell, hashIvec3(cell.x, circle, cell.y)), rng, c, rng.range(26, 34), height);
}

// ---- builders -------------------------------------------------------------------

// Highest air voxel of an air ellipsoid's column (the voxel just under the ceiling), or nullopt.
std::optional<i32> ceilingIn(const Op& air, i32 x, i32 z) {
    for (i32 y = air.hi.y; y >= air.lo.y; --y)
        if (air.inside(ivec3(x, y, z)))
            return y;
    return std::nullopt;
}

void mushroomCap(Plan& p, ivec3 top, i32 r, Mat cap, bool droop) {
    // A dome: the widest layer at the stem's top, narrowing above; a drooping rim below.
    for (i32 dy = 0; dy <= 1; ++dy) {
        const i32 rr = r - dy;
        for (i32 dz = -rr; dz <= rr; ++dz)
            for (i32 dx = -rr; dx <= rr; ++dx)
                if (dx * dx + dz * dz <= rr * rr + rr)
                    p.set(top + ivec3(dx, dy, dz), cap, Mode::Open);
    }
    if (droop)
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                const i32 d2 = dx * dx + dz * dz;
                if (d2 <= r * r + r && d2 > (r - 1) * (r - 1) + (r - 1))
                    p.set(top + ivec3(dx, -1, dz), cap, Mode::Open);
            }
}

// Positions spread over a disc of radius r around c with at least `gap` between them.
std::vector<ivec2> scatter(Rng& rng, ivec2 c, i32 r, u32 count, i32 gap) {
    std::vector<ivec2> out;
    for (u32 tries = 0; tries < count * 12 && out.size() < count; ++tries) {
        const ivec2 q(c.x + rng.range(-r, r), c.y + rng.range(-r, r));
        const ivec2 d = q - c;
        if (d.x * d.x + d.y * d.y > r * r)
            continue;
        if (std::any_of(out.begin(), out.end(), [&](ivec2 o) {
                const ivec2 e = o - q;
                return e.x * e.x + e.y * e.y < gap * gap;
            }))
            continue;
        out.push_back(q);
    }
    return out;
}

// Columns of a ragged disc: calls fn(x, z, ground, t) with t = distance / edge radius (0..1).
template <class Fn>
void forDisc(const worldgen::Generator& g, const Site& s, f32 radius, Fn&& fn) {
    const i32 r = static_cast<i32>(std::ceil(radius));
    for (i32 dz = -r; dz <= r; ++dz)
        for (i32 dx = -r; dx <= r; ++dx) {
            const f32 edge = radius * edgeScale(dx, dz, s.seed);
            const f32 d = std::sqrt(static_cast<f32>(dx * dx + dz * dz));
            if (d > edge)
                continue;
            const i32 x = s.centre.x + dx, z = s.centre.z + dz;
            fn(x, z, g.surfaceHeight(x, z), d / edge);
        }
}

void buildCandyMeadow(const Impl& im, const worldgen::Generator& g, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const f32 R = static_cast<f32>(s.radius);
    std::vector<ivec2> giants = scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 5, static_cast<u32>(rng.range(4, 7)), 7);
    std::vector<ivec2> rocks = scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 3, static_cast<u32>(rng.range(3, 5)), 6);
    auto near = [](const std::vector<ivec2>& v, i32 x, i32 z, i32 r) {
        return std::any_of(v.begin(), v.end(), [&](ivec2 q) { return std::abs(q.x - x) <= r && std::abs(q.y - z) <= r; });
    };
    forDisc(g, s, R, [&](i32 x, i32 z, i32 h, f32 t) {
        const u64 hh = voxelHash(s.seed, ivec3(x, 0, z));
        if (t > 0.85f && unitHash(hh) < (t - 0.85f) / 0.15f)
            return; // a soft edge: the meadow frays into the grass around it
        const bool pink = wobble(x, z, s.seed) > -0.3f;
        p.set(ivec3(x, h, z), Mat{pink ? im.candyGrass : im.mintGrass});
        p.column(ivec3(x, 0, z), h + 1, h + 2, Mat{im.air}, Mode::Open); // clears tall grass
        const f32 roll = unitHash(hh >> 3);
        if (near(giants, x, z, 1) || near(rocks, x, z, 2))
            return;
        if (roll < 0.06f)
            p.set(ivec3(x, h + 1, z), Mat{im.stripedMushroom});
        else if (roll < 0.10f)
            p.set(ivec3(x, h + 1, z), Mat{im.pinkPetals});
        else if (roll < 0.12f)
            p.set(ivec3(x, h + 1, z), Mat{im.allium});
    });
    for (const ivec2 q : giants) {
        const i32 h = g.surfaceHeight(q.x, q.y);
        const i32 tall = rng.range(4, 7);
        p.column(ivec3(q.x, 0, q.y), h + 1, h + tall, Mat{im.stem});
        mushroomCap(p, ivec3(q.x, h + tall + 1, q.y), rng.range(2, 3), Mat{im.candyCap}, true);
    }
    for (const ivec2 q : rocks) {
        // A heap of sugar crystals with a spire or two.
        const i32 h = g.surfaceHeight(q.x, q.y);
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dx = -1; dx <= 1; ++dx)
                if ((dx == 0 && dz == 0) || rng.chance(0.55f))
                    p.set(ivec3(q.x + dx, h + 1, q.y + dz), Mat{im.sugarCrystal});
        p.column(ivec3(q.x, 0, q.y), h + 1, h + rng.range(2, 4), Mat{im.sugarCrystal});
        if (rng.chance(0.5f))
            p.column(ivec3(q.x + rng.range(-1, 1), 0, q.y + rng.range(-1, 1)), h + 1, h + 2, Mat{im.sugarCrystal});
    }
}

void buildPaintedMesa(const Impl& im, const worldgen::Generator& g, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const f32 rx = static_cast<f32>(rng.range(13, 17)), rz = static_cast<f32>(rng.range(13, 17));
    const i32 H = s.height;
    // The butte stands on the highest ground under it, so the badlands around
    // never bury it.
    i32 base = s.centre.y;
    for (i32 dz = -16; dz <= 16; dz += 4)
        for (i32 dx = -16; dx <= 16; dx += 4)
            base = std::max(base, g.surfaceHeight(s.centre.x + dx, s.centre.z + dz));
    // Bands from the bottom up, each 1-2 m: orange, cream, lavender, red, brown.
    const std::array<BlockId, 9> kBands{im.orangeTerracotta, im.whiteTerracotta, im.lavenderTerracotta,
                                        im.lavenderTerracotta, im.terracotta, im.whiteTerracotta,
                                        im.orangeTerracotta, im.lavenderTerracotta, im.brownTerracotta};
    std::vector<BlockId> bands;
    for (usize i = 0; bands.size() < static_cast<usize>(H + 2); i = (i + 1) % kBands.size()) {
        const i32 n = rng.range(1, 2);
        for (i32 k = 0; k < n; ++k)
            bands.push_back(kBands[i]);
    }
    const f32 ph = rng.uniform(0.0f, 6.28f);
    for (i32 dz = -static_cast<i32>(rz) - 2; dz <= static_cast<i32>(rz) + 2; ++dz)
        for (i32 dx = -static_cast<i32>(rx) - 2; dx <= static_cast<i32>(rx) + 2; ++dx) {
            const f32 ang = std::atan2(static_cast<f32>(dz), static_cast<f32>(dx));
            const f32 d = std::sqrt(static_cast<f32>(dx * dx) / (rx * rx) + static_cast<f32>(dz * dz) / (rz * rz)) *
                          (1.0f + 0.08f * std::sin(4.0f * ang + ph) + 0.05f * std::sin(9.0f * ang + ph * 2.0f));
            if (d > 1.0f)
                continue;
            // A flat top, then terraced slopes in 3 m steps.
            i32 top = H;
            if (d > 0.62f)
                top = static_cast<i32>(std::floor(static_cast<f32>(H) * (1.0f - (d - 0.62f) / 0.38f) / 3.0f)) * 3;
            if (top <= 0)
                continue;
            const i32 x = s.centre.x + dx, z = s.centre.z + dz;
            const i32 ground = g.surfaceHeight(x, z);
            for (i32 y = std::min(ground, base) - 2; y <= base + top; ++y)
                p.set(ivec3(x, y, z), Mat{bands[static_cast<usize>(std::clamp(y - base, 0, static_cast<i32>(bands.size()) - 1))]});
            if (top == H) {
                p.set(ivec3(x, base + top, z), Mat{im.redSand});
                const f32 roll = unitHash(voxelHash(s.seed, ivec3(x, 1, z)));
                if (roll < 0.07f)
                    p.set(ivec3(x, base + top + 1, z), Mat{im.dryGrass});
                else if (roll < 0.09f)
                    p.set(ivec3(x, base + top + 1, z), Mat{im.deadBush});
            }
            if (ground > base + top)
                p.column(ivec3(x, 0, z), base + top + 1, ground, Mat{im.air});
        }
    // Turquoise pools around the foot of the butte.
    const i32 pools = rng.range(2, 4);
    for (i32 i = 0; i < pools; ++i) {
        const f32 a = rng.uniform(0.0f, 6.28f);
        const f32 far = rng.uniform(1.3f, 1.6f);
        const ivec3 pc(s.centre.x + static_cast<i32>(std::cos(a) * rx * far), 0,
                       s.centre.z + static_cast<i32>(std::sin(a) * rz * far));
        const i32 pr = rng.range(2, 3);
        i32 level = 1 << 20;
        for (i32 dz = -pr - 1; dz <= pr + 1; ++dz)
            for (i32 dx = -pr - 1; dx <= pr + 1; ++dx)
                level = std::min(level, g.surfaceHeight(pc.x + dx, pc.z + dz));
        for (i32 dz = -pr - 1; dz <= pr + 1; ++dz)
            for (i32 dx = -pr - 1; dx <= pr + 1; ++dx) {
                const i32 d2 = dx * dx + dz * dz;
                const i32 x = pc.x + dx, z = pc.z + dz;
                const i32 ground = g.surfaceHeight(x, z);
                if (d2 <= pr * pr) { // water over a turquoise bowl
                    p.set(ivec3(x, level - 2, z), Mat{im.turquoiseTerracotta});
                    p.column(ivec3(x, 0, z), level - 1, level, Mat{im.water});
                    p.column(ivec3(x, 0, z), level + 1, ground + 1, Mat{im.air});
                } else if (d2 <= (pr + 1) * (pr + 1) + 1) { // the rim
                    p.column(ivec3(x, 0, z), level - 2, level, Mat{im.turquoiseTerracotta});
                }
            }
    }
}

void autumnTree(const Impl& im, Plan& p, Rng& rng, ivec3 at) {
    const bool birch = rng.chance(0.3f);
    const i32 trunk = rng.range(5, 7);
    p.column(at, at.y + 1, at.y + trunk, Mat{birch ? im.birchLog : im.oakLog});
    const std::array<BlockId, 3> leaves{im.redLeaves, im.goldLeaves, im.copperLeaves};
    const usize main = static_cast<usize>(rng.range(0, 2));
    const usize other = (main + static_cast<usize>(rng.range(1, 2))) % 3;
    const f32 r = rng.uniform(2.4f, 3.3f);
    const vec3 c = vec3(at) + vec3(0.0f, static_cast<f32>(trunk) - 0.5f, 0.0f);
    p.ellipsoid(c, vec3(r, r * 0.85f, r), Mat{leaves[main], leaves[other], 25}, Mode::Open, at.y + trunk - 2);
}

void buildAutumnHollow(const Impl& im, const worldgen::Generator& g, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const ivec2 c(s.centre.x, s.centre.z);
    const std::vector<ivec2> trees = scatter(rng, c, s.radius - 3, static_cast<u32>(s.radius * s.radius / 40), 5);
    forDisc(g, s, static_cast<f32>(s.radius), [&](i32 x, i32 z, i32 h, f32 t) {
        const u64 hh = voxelHash(s.seed, ivec3(x, 0, z));
        const f32 roll = unitHash(hh);
        p.column(ivec3(x, 0, z), h + 1, h + 2, Mat{im.air}, Mode::Open);
        if (wobble(x, z, s.seed) > 1.4f)
            p.set(ivec3(x, h, z), Mat{im.podzol});
        if (t > 0.9f && roll < 0.5f)
            return;
        if (roll < 0.42f)
            p.set(ivec3(x, h + 1, z), Mat{im.leafLitter});
        else if (roll < 0.45f)
            p.set(ivec3(x, h + 1, z), Mat{im.fern});
        else if (roll < 0.455f && t < 0.8f)
            p.set(ivec3(x, h + 1, z), Mat{im.pumpkin});
    });
    for (const ivec2 q : trees)
        autumnTree(im, p, rng, ivec3(q.x, g.surfaceHeight(q.x, q.y), q.y));
}

void buildGlassDunes(const Impl& im, const worldgen::Generator& g, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const f32 a = rng.uniform(0.0f, 6.28f), b = rng.uniform(0.0f, 6.28f);
    forDisc(g, s, static_cast<f32>(s.radius), [&](i32 x, i32 z, i32 h, f32 t) {
        const f32 fx = static_cast<f32>(x), fz = static_cast<f32>(z);
        const f32 dune = (std::sin(fx * 0.16f + a) * std::cos(fz * 0.1f + b) + 1.0f) * 1.6f * (1.0f - t * t);
        const i32 top = h + static_cast<i32>(std::lround(dune));
        p.column(ivec3(x, 0, z), h - 2, top, Mat{im.sunsetSand});
        p.column(ivec3(x, 0, z), top + 1, top + 3, Mat{im.air}, Mode::Open);
        if (unitHash(voxelHash(s.seed, ivec3(x, 2, z))) < 0.015f)
            p.set(ivec3(x, top, z), Mat{im.roseGlass});
    });
    // Lightning glass: tapered spikes, each one colour, some leaning.
    const std::array<BlockId, 3> glass{im.roseGlass, im.amberGlass, im.violetGlass};
    const std::vector<ivec2> spikes = scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 5,
                                              static_cast<u32>(rng.range(8, 14)), 5);
    for (const ivec2 q : spikes) {
        const BlockId m = glass[static_cast<usize>(rng.range(0, 2))];
        const i32 ground = g.surfaceHeight(q.x, q.y);
        const i32 tall = rng.range(4, 11);
        const f32 base = rng.uniform(0.9f, 1.8f);
        const vec2 lean(rng.uniform(-0.22f, 0.22f), rng.uniform(-0.22f, 0.22f));
        for (i32 k = -2; k <= tall; ++k) {
            const f32 r = base * (1.0f - static_cast<f32>(std::max(0, k)) / static_cast<f32>(tall + 1)) + 0.35f;
            const vec2 off = lean * static_cast<f32>(std::max(0, k));
            const i32 ri = static_cast<i32>(std::ceil(r));
            for (i32 dz = -ri; dz <= ri; ++dz)
                for (i32 dx = -ri; dx <= ri; ++dx) {
                    const f32 ex = static_cast<f32>(dx) - off.x, ez = static_cast<f32>(dz) - off.y;
                    if (ex * ex + ez * ez <= r * r)
                        p.set(ivec3(q.x + dx, ground + k, q.y + dz), Mat{m});
                }
        }
    }
}

void buildRainbowFalls(const Impl& im, const worldgen::Generator& g, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const vec2 dir = glm::normalize(vec2(static_cast<f32>(s.dir.x), static_cast<f32>(s.dir.z)));
    const vec2 lat(-dir.y, dir.x);
    struct Terrace {
        vec2 c;
        f32 r;
        i32 level;
    };
    std::vector<Terrace> ts;
    // Hot blue springs at the top, cooling to yellow and rust down the slope.
    const std::array<BlockId, 7> floors{im.travertineAqua,   im.travertineAqua, im.travertineYellow, im.travertineYellow,
                                        im.travertineRust,   im.travertineRust, im.travertineRust};
    vec2 c(static_cast<f32>(s.centre.x), static_cast<f32>(s.centre.z));
    i32 level = s.centre.y;
    f32 r = rng.uniform(4.5f, 6.0f);
    const i32 count = rng.range(5, 6);
    for (i32 i = 0; i < count; ++i) {
        ts.push_back({c, r, level});
        const f32 nr = rng.uniform(4.0f, 6.0f);
        c += dir * (r + nr - 0.6f) + lat * rng.uniform(-1.2f, 1.2f);
        r = nr;
        const i32 ground = g.surfaceHeight(static_cast<i32>(std::lround(c.x)), static_cast<i32>(std::lround(c.y)));
        level = std::clamp(ground + 1, level - 3, level - 1);
    }
    // Carve the hillside above every terrace first, then build them from the
    // bottom up so each higher rim stays whole where two terraces meet.
    for (const Terrace& t : ts) {
        const i32 R = static_cast<i32>(std::ceil(t.r)) + 2;
        for (i32 dz = -R; dz <= R; ++dz)
            for (i32 dx = -R; dx <= R; ++dx) {
                const f32 d = glm::length(vec2(static_cast<f32>(dx), static_cast<f32>(dz)));
                if (d > t.r + 1.5f)
                    continue;
                const ivec3 q(static_cast<i32>(std::lround(t.c.x)) + dx, 0, static_cast<i32>(std::lround(t.c.y)) + dz);
                p.column(q, t.level + 2, t.level + 10, Mat{im.air});
            }
    }
    for (usize i = ts.size(); i-- > 0;) {
        const Terrace& t = ts[i];
        const BlockId bed = floors[i % floors.size()];
        const i32 R = static_cast<i32>(std::ceil(t.r)) + 2;
        for (i32 dz = -R; dz <= R; ++dz)
            for (i32 dx = -R; dx <= R; ++dx) {
                const vec2 o(static_cast<f32>(dx), static_cast<f32>(dz));
                const f32 d = glm::length(o);
                const ivec3 q(static_cast<i32>(std::lround(t.c.x)) + dx, 0, static_cast<i32>(std::lround(t.c.y)) + dz);
                const i32 ground = g.surfaceHeight(q.x, q.z);
                if (d <= t.r - 1.0f) { // the pool: coloured bed, one deep so the colour shows
                    p.column(q, std::min(ground, t.level - 1) - 2, t.level - 1, Mat{bed});
                    p.set(q + ivec3(0, t.level, 0), Mat{im.water});
                    p.set(q + ivec3(0, t.level + 1, 0), Mat{im.air});
                } else if (d <= t.r) { // the rim, a step above the water: cream lip, coloured crust
                    p.column(q, std::min(ground, t.level - 1) - 2, t.level, Mat{bed});
                    p.set(q + ivec3(0, t.level + 1, 0), Mat{im.travertine, bed, 25});
                } else if (d <= t.r + 1.5f) {
                    // The terrace's outer face: mineral streaks on the downhill side.
                    const bool downhill = glm::dot(o, dir) > 0.3f * d;
                    const BlockId face = downhill && unitHash(voxelHash(s.seed, q)) < 0.8f ? bed : im.travertine;
                    if (ground < t.level)
                        p.column(q, ground - 1, t.level, Mat{face, im.travertine, 20});
                    else
                        p.set(q + ivec3(0, ground, 0), Mat{im.travertine});
                }
            }
    }
}

// A cavern: an air dome over a flat floor, inside a shell of `wall` (rock only,
// so caves that cross it stay open). Returns the air op (for ceilings).
Op cavern(const Impl& im, Plan& p, const Site& s, Mat wall, Mat floor, i32 floorDepth) {
    const vec3 c = vec3(s.centre) + vec3(0.0f, 1.0f, 0.0f);
    const f32 R = static_cast<f32>(s.radius), H = static_cast<f32>(s.height);
    p.ellipsoid(c, vec3(R + 2.5f, H + 2.5f, R + 2.5f), wall, Mode::Rock, s.centre.y - floorDepth);
    p.ellipsoid(vec3(s.centre) + vec3(0.0f, 0.5f, 0.0f), vec3(R + 1.0f, static_cast<f32>(floorDepth) + 0.5f, R + 1.0f),
                floor, Mode::Set, s.centre.y - floorDepth, s.centre.y);
    p.ellipsoid(c, vec3(R, H, R), Mat{im.air}, Mode::Set, s.centre.y + 1);
    return p.ops.back();
}

// Floor columns of a cavern: fn(x, z, t) with t = XZ distance / radius.
template <class Fn>
void forFloor(const Site& s, Fn&& fn) {
    const i32 R = s.radius - 1;
    for (i32 dz = -R; dz <= R; ++dz)
        for (i32 dx = -R; dx <= R; ++dx) {
            const f32 d = std::sqrt(static_cast<f32>(dx * dx + dz * dz));
            if (d <= static_cast<f32>(R))
                fn(s.centre.x + dx, s.centre.z + dz, d / static_cast<f32>(s.radius));
        }
}

void buildGeode(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const f32 roll = rng.unit();
    const BlockId crystal = roll < 0.6f ? im.amethyst : roll < 0.85f ? im.citrine : im.roseQuartz;
    const BlockId cluster = roll < 0.6f ? im.amethystCluster : roll < 0.85f ? im.citrineCluster : im.roseQuartzCluster;
    const vec3 c = vec3(s.centre);
    const f32 r = static_cast<f32>(s.radius);
    const vec3 squash(1.0f, rng.uniform(0.8f, 1.0f), rng.uniform(0.85f, 1.1f));
    p.ellipsoid(c, (r + 2.2f) * squash, Mat{im.calcite}, Mode::Rock);
    p.ellipsoid(c, (r + 1.1f) * squash, Mat{crystal}, Mode::Rock);
    p.ellipsoid(c, r * squash, Mat{im.air});
    const Op air = p.ops.back();
    // Clusters grow on the inner wall: an air voxel with crystal just outward.
    const i32 tries = s.radius * s.radius * 6;
    for (i32 i = 0; i < tries; ++i) {
        const vec3 d = glm::normalize(vec3(rng.uniform(-1.0f, 1.0f), rng.uniform(-1.0f, 1.0f), rng.uniform(-1.0f, 1.0f)) + vec3(1e-4f));
        const ivec3 v = ivec3(glm::round(c + d * (r - 0.6f) * squash));
        const vec3 a = glm::abs(d);
        const ivec3 out = a.x >= a.y && a.x >= a.z ? ivec3(d.x > 0 ? 1 : -1, 0, 0)
                          : a.y >= a.z            ? ivec3(0, d.y > 0 ? 1 : -1, 0)
                                                  : ivec3(0, 0, d.z > 0 ? 1 : -1);
        if (air.inside(v) && !air.inside(v + out) && rng.chance(0.55f))
            p.set(v, Mat{cluster});
    }
}

void buildGrotto(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.stone, im.dirt, 15}, Mat{im.glowMycelium}, 2);
    p.ellipsoid(vec3(s.centre) + vec3(0.0f, 0.5f, 0.0f), vec3(static_cast<f32>(s.radius) + 1.0f, 2.5f, static_cast<f32>(s.radius) + 1.0f),
                Mat{im.dirt}, Mode::Set, s.centre.y - 2, s.centre.y - 1);
    const std::vector<ivec2> giants = scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 4,
                                              static_cast<u32>(rng.range(6, 10)), 6);
    forFloor(s, [&](i32 x, i32 z, f32) {
        const f32 roll = unitHash(voxelHash(s.seed, ivec3(x, 0, z)));
        if (std::any_of(giants.begin(), giants.end(), [&](ivec2 q) { return std::abs(q.x - x) <= 1 && std::abs(q.y - z) <= 1; }))
            return;
        if (roll < 0.06f)
            p.set(ivec3(x, s.centre.y + 1, z), Mat{im.glowshroomBlue});
        else if (roll < 0.11f)
            p.set(ivec3(x, s.centre.y + 1, z), Mat{im.glowshroomMagenta});
    });
    for (const ivec2 q : giants) {
        const std::optional<i32> ceil = ceilingIn(air, q.x, q.y);
        if (!ceil)
            continue;
        const i32 room = *ceil - s.centre.y;
        if (room < 6)
            continue;
        const i32 tall = std::min(rng.range(4, 8), room - 3);
        p.column(ivec3(q.x, 0, q.y), s.centre.y + 1, s.centre.y + tall, Mat{im.stem});
        mushroomCap(p, ivec3(q.x, s.centre.y + tall + 1, q.y), rng.range(2, 3),
                    Mat{rng.chance(0.5f) ? im.capBlue : im.capMagenta}, rng.chance(0.6f));
    }
    // A few glowshrooms on ledges of the walls and ceiling: hanging tufts.
    for (i32 i = 0; i < s.radius * 2; ++i) {
        const i32 x = s.centre.x + rng.range(-s.radius + 2, s.radius - 2), z = s.centre.z + rng.range(-s.radius + 2, s.radius - 2);
        if (const std::optional<i32> ceil = ceilingIn(air, x, z))
            p.set(ivec3(x, *ceil, z), Mat{rng.chance(0.5f) ? im.glowshroomBlue : im.glowshroomMagenta});
    }
}

void buildIceCave(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.packedIce, im.bubbleIce, 30}, Mat{im.packedIce, im.bubbleIce, 35, im.snow, 20}, 2);
    // Ice pillars from floor to ceiling.
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 4, static_cast<u32>(rng.range(2, 4)), 8))
        if (const std::optional<i32> ceil = ceilingIn(air, q.x, q.y)) {
            const i32 w = rng.range(0, 1);
            p.add(ivec3(q.x - w, s.centre.y + 1, q.y - w), ivec3(q.x + w, *ceil, q.y + w), Mat{im.packedIce, im.bubbleIce, 40});
        }
    // Icicle chandeliers: clusters of hanging icicles, longest in the middle.
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 3, static_cast<u32>(rng.range(5, 9)), 5)) {
        for (i32 dz = -2; dz <= 2; ++dz)
            for (i32 dx = -2; dx <= 2; ++dx) {
                const i32 d2 = dx * dx + dz * dz;
                if (d2 > 5 || (d2 > 0 && !rng.chance(0.7f)))
                    continue;
                const std::optional<i32> ceil = ceilingIn(air, q.x + dx, q.y + dz);
                if (!ceil)
                    continue;
                const i32 len = std::min(d2 == 0 ? rng.range(3, 4) : d2 <= 2 ? rng.range(2, 3) : 1, *ceil - s.centre.y - 3);
                for (i32 k = 0; k < len; ++k)
                    p.set(ivec3(q.x + dx, *ceil - k, q.y + dz), Mat{im.icicle});
            }
    }
    // Loose icicles elsewhere.
    for (i32 i = 0; i < s.radius * 3; ++i) {
        const i32 x = s.centre.x + rng.range(-s.radius + 1, s.radius - 1), z = s.centre.z + rng.range(-s.radius + 1, s.radius - 1);
        if (const std::optional<i32> ceil = ceilingIn(air, x, z))
            p.set(ivec3(x, *ceil, z), Mat{im.icicle}, Mode::Open);
    }
}

void buildVerdigrisVault(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.deepstone}, Mat{im.deepstone}, 2);
    // Jade veins in the walls.
    const vec3 c = vec3(s.centre) + vec3(0.0f, 1.0f, 0.0f);
    for (i32 i = 0; i < 14; ++i) {
        const vec3 d = glm::normalize(vec3(rng.uniform(-1.0f, 1.0f), rng.uniform(0.0f, 0.8f), rng.uniform(-1.0f, 1.0f)) + vec3(1e-4f));
        const vec3 at = c + d * vec3(static_cast<f32>(s.radius) + 1.2f, static_cast<f32>(s.height) + 1.2f, static_cast<f32>(s.radius) + 1.2f);
        p.ellipsoid(at, vec3(rng.uniform(0.8f, 1.6f)), Mat{im.jadeOre, im.copperOre, 30}, Mode::Rock);
    }
    // The vault: a weathered copper hall, its walls fallen in places.
    const i32 hx = rng.range(7, 10), hz = rng.range(6, 9);
    const ivec3 o = s.centre;
    for (i32 dz = -hz; dz <= hz; ++dz)
        for (i32 dx = -hx; dx <= hx; ++dx) {
            const ivec3 q = o + ivec3(dx, 0, dz);
            const bool checker = ((dx + dz) & 1) == 0;
            p.set(q, Mat{checker ? im.cutVerdigris : im.verdigrisBlock});
            const bool edge = std::abs(dx) == hx || std::abs(dz) == hz;
            if (!edge)
                continue;
            const bool corner = std::abs(dx) == hx && std::abs(dz) == hz;
            const bool door = (dx == 0 && std::abs(dz) == hz) || (dz == 0 && std::abs(dx) == hx);
            i32 h = corner ? rng.range(4, 6) : rng.range(0, 5);
            if (door)
                h = 0;
            h = std::min(h, s.height - 2);
            if (h > 0)
                p.column(q, o.y + 1, o.y + h, Mat{im.verdigrisBricks, im.cutVerdigris, 15, im.verdigrisBlock, 10});
        }
    // Pillars with copper lanterns, and the hoard in the middle.
    for (i32 sx : {-1, 1})
        for (i32 sz : {-1, 1}) {
            const ivec3 q = o + ivec3(sx * (hx / 2), 0, sz * (hz / 2));
            const i32 h = std::min(rng.range(3, 5), s.height - 3);
            p.column(q, o.y + 1, o.y + h, Mat{im.cutVerdigris});
            p.set(q + ivec3(0, h + 1, 0), Mat{im.copperLantern});
        }
    if (im.chest != kInvalidBlock) {
        p.set(o + ivec3(0, 1, 0), Mat{im.chest});
        p.info.chests.push_back({o + ivec3(0, 1, 0), "verdigris_chest"});
    }
    // Moss-green rubble around the hall.
    forFloor(s, [&](i32 x, i32 z, f32 t) {
        if (std::abs(x - o.x) <= hx + 1 && std::abs(z - o.z) <= hz + 1)
            return;
        const f32 roll = unitHash(voxelHash(s.seed, ivec3(x, 0, z)));
        if (roll < 0.04f && t < 0.85f)
            p.set(ivec3(x, o.y + 1, z), Mat{im.verdigrisBricks, im.verdigrisBlock, 40});
        else if (roll < 0.07f)
            p.set(ivec3(x, o.y, z), Mat{im.verdigrisBlock});
    });
    (void)air;
}

void buildInkGarden(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.inkstone}, Mat{im.inkstone}, 2);
    // Ink pools sunk into the floor.
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 4, static_cast<u32>(rng.range(4, 7)), 7)) {
        const f32 r = rng.uniform(1.6f, 3.4f);
        p.ellipsoid(vec3(static_cast<f32>(q.x), static_cast<f32>(s.centre.y), static_cast<f32>(q.y)), vec3(r, 1.2f, r * rng.uniform(0.7f, 1.3f)),
                    Mat{im.inkPool}, Mode::Set, s.centre.y, s.centre.y);
    }
    // Glowing vines hang from the ceiling and creep over the floor.
    forFloor(s, [&](i32 x, i32 z, f32) {
        const f32 roll = unitHash(voxelHash(s.seed, ivec3(x, 0, z)));
        if (roll < 0.14f) {
            if (const std::optional<i32> ceil = ceilingIn(air, x, z)) {
                const i32 len = std::min(1 + static_cast<i32>(unitHash(voxelHash(s.seed, ivec3(x, 1, z))) * 6.0f), *ceil - s.centre.y - 2);
                for (i32 k = 0; k < len; ++k)
                    p.set(ivec3(x, *ceil - k, z), Mat{im.inkVine});
            }
        } else if (roll < 0.18f) {
            p.set(ivec3(x, s.centre.y + 1, z), Mat{im.inkVine}, Mode::Open);
        }
    });
    // Inkstone spires.
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 3, static_cast<u32>(rng.range(3, 6)), 6))
        if (const std::optional<i32> ceil = ceilingIn(air, q.x, q.y))
            p.column(ivec3(q.x, 0, q.y), s.centre.y + 1, s.centre.y + std::min(rng.range(2, 6), *ceil - s.centre.y - 1), Mat{im.inkstone});
}

void boneTree(const Impl& im, Plan& p, Rng& rng, ivec3 at, i32 room) {
    const i32 trunk = std::min(rng.range(4, 7), room - 3);
    if (trunk < 3)
        return;
    p.column(at, at.y + 1, at.y + trunk, Mat{im.bone});
    // Bare branches reaching up and out from the top half.
    const i32 branches = rng.range(3, 5);
    for (i32 b = 0; b < branches; ++b) {
        const f32 a = static_cast<f32>(b) * 6.283f / static_cast<f32>(branches) + rng.uniform(-0.4f, 0.4f);
        const vec2 d(std::cos(a), std::sin(a));
        ivec3 q = at + ivec3(0, rng.range(trunk / 2 + 1, trunk), 0);
        const i32 len = rng.range(2, 4);
        for (i32 k = 1; k <= len; ++k) {
            const ivec3 next = at + ivec3(static_cast<i32>(std::lround(d.x * static_cast<f32>(k))), 0,
                                          static_cast<i32>(std::lround(d.y * static_cast<f32>(k))));
            q = ivec3(next.x, std::min(q.y + (k % 2), at.y + room - 2), next.z);
            p.set(q, Mat{im.bone}, Mode::Open);
        }
    }
}

void buildBoneOrchard(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.deepstone}, Mat{im.ash}, 2);
    forFloor(s, [&](i32 x, i32 z, f32) {
        const f32 roll = unitHash(voxelHash(s.seed, ivec3(x, 0, z)));
        if (roll < 0.28f)
            p.set(ivec3(x, s.centre.y + 1, z), Mat{im.glowMoss});
        else if (roll < 0.30f)
            p.set(ivec3(x, s.centre.y + 1, z), Mat{im.bone});
    });
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 4, static_cast<u32>(rng.range(7, 12)), 6))
        if (const std::optional<i32> ceil = ceilingIn(air, q.x, q.y))
            boneTree(im, p, rng, ivec3(q.x, s.centre.y, q.y), *ceil - s.centre.y);
}

void buildGlassworks(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.obsidian, im.hellrock, 40}, Mat{im.obsidianGlass}, 2);
    const f32 a = rng.uniform(0.0f, 6.28f), b = rng.uniform(0.0f, 6.28f);
    // Molten cracks running through the glass plain.
    forFloor(s, [&](i32 x, i32 z, f32) {
        const f32 fx = static_cast<f32>(x), fz = static_cast<f32>(z);
        const f32 v = std::sin(fx * 0.23f + a) * std::cos(fz * 0.19f + b) + 0.5f * std::sin((fx - fz) * 0.11f + b);
        if (std::abs(v) < 0.09f)
            p.set(ivec3(x, s.centre.y, z), Mat{im.moltenGlass});
    });
    // Black glass spires, and a few lava pockets.
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 4, static_cast<u32>(rng.range(6, 11)), 6)) {
        const std::optional<i32> ceil = ceilingIn(air, q.x, q.y);
        if (!ceil)
            continue;
        const i32 tall = std::min(rng.range(3, 9), *ceil - s.centre.y - 1);
        const f32 base = rng.uniform(0.8f, 1.6f);
        for (i32 k = 1; k <= tall; ++k) {
            const f32 r = base * (1.0f - static_cast<f32>(k - 1) / static_cast<f32>(tall)) + 0.3f;
            const i32 ri = static_cast<i32>(std::ceil(r));
            for (i32 dz = -ri; dz <= ri; ++dz)
                for (i32 dx = -ri; dx <= ri; ++dx)
                    if (static_cast<f32>(dx * dx + dz * dz) <= r * r)
                        p.set(ivec3(q.x + dx, s.centre.y + k, q.y + dz), Mat{im.obsidianGlass});
        }
    }
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 3, static_cast<u32>(rng.range(2, 3)), 10)) {
        const i32 r = rng.range(1, 2);
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx)
                if (dx * dx + dz * dz <= r * r)
                    p.set(ivec3(q.x + dx, s.centre.y, q.y + dz), Mat{im.lava});
    }
}

void buildSulfurFlats(const Impl& im, const Site& s, Plan& p) {
    Rng rng{s.seed};
    const Op air = cavern(im, p, s, Mat{im.hellrock, im.brimstone, 20}, Mat{im.sulfurCrust, im.brimstone, 12}, 2);
    // Vents on low cones of crust.
    for (const ivec2 q : scatter(rng, ivec2(s.centre.x, s.centre.z), s.radius - 3, static_cast<u32>(rng.range(8, 14)), 5)) {
        const i32 h = rng.range(0, 2);
        for (i32 k = 0; k < h; ++k) {
            const i32 r = h - k;
            for (i32 dz = -r; dz <= r; ++dz)
                for (i32 dx = -r; dx <= r; ++dx)
                    if (dx * dx + dz * dz <= r * r + 1)
                        p.set(ivec3(q.x + dx, s.centre.y + 1 + k, q.y + dz), Mat{im.sulfurCrust});
        }
        p.set(ivec3(q.x, s.centre.y + h, q.y), Mat{im.sulfurVent});
        p.set(ivec3(q.x, s.centre.y + h + 1, q.y), Mat{im.air});
    }
    // Crusty lumps.
    forFloor(s, [&](i32 x, i32 z, f32) {
        if (unitHash(voxelHash(s.seed, ivec3(x, 0, z))) < 0.03f)
            p.set(ivec3(x, s.centre.y + 1, z), Mat{im.sulfurCrust}, Mode::Open);
    });
    (void)air;
}

Plan buildPlan(const Impl& im, const worldgen::Generator& g, const Site& s) {
    Plan p;
    p.info.kind = s.kind;
    p.info.centre = s.centre;
    p.info.radius = s.radius;
    switch (s.kind) {
    case DiscoveryKind::CandyMeadow: buildCandyMeadow(im, g, s, p); break;
    case DiscoveryKind::PaintedMesa: buildPaintedMesa(im, g, s, p); break;
    case DiscoveryKind::AutumnHollow: buildAutumnHollow(im, g, s, p); break;
    case DiscoveryKind::GlassDunes: buildGlassDunes(im, g, s, p); break;
    case DiscoveryKind::RainbowFalls: buildRainbowFalls(im, g, s, p); break;
    case DiscoveryKind::GeodePocket: buildGeode(im, s, p); break;
    case DiscoveryKind::GlowshroomGrotto: buildGrotto(im, s, p); break;
    case DiscoveryKind::CrystalIceCave: buildIceCave(im, s, p); break;
    case DiscoveryKind::VerdigrisVault: buildVerdigrisVault(im, s, p); break;
    case DiscoveryKind::InkGarden: buildInkGarden(im, s, p); break;
    case DiscoveryKind::BoneOrchard: buildBoneOrchard(im, s, p); break;
    case DiscoveryKind::ObsidianGlassworks: buildGlassworks(im, s, p); break;
    case DiscoveryKind::SulfurFlats: buildSulfurFlats(im, s, p); break;
    case DiscoveryKind::Count: break;
    }
    // Everything must stay inside the site's bounds (so sitesIn finds every
    // chunk an area touches): clip any op that strays.
    for (Op& op : p.ops) {
        op.lo = glm::max(op.lo, s.lo);
        op.hi = glm::min(op.hi, s.hi);
    }
    std::erase_if(p.ops, [](const Op& op) { return glm::any(glm::greaterThan(op.lo, op.hi)); });
    p.info.lo = s.lo;
    p.info.hi = s.hi;
    if (!p.ops.empty()) {
        p.info.lo = p.ops.front().lo;
        p.info.hi = p.ops.front().hi;
        for (const Op& op : p.ops) {
            p.info.lo = glm::min(p.info.lo, op.lo);
            p.info.hi = glm::max(p.info.hi, op.hi);
        }
    }
    return p;
}

} // namespace

// ---- pass ----------------------------------------------------------------------

DiscoveryPass::DiscoveryPass(const world::BlockRegistry& registry, std::shared_ptr<const TownPass> towns,
                             std::shared_ptr<const StructurePass> structures, const DiscoveryParams& params)
    : m_params(params), m_impl(std::make_unique<Impl>()) {
    Impl& im = *m_impl;
    im.registry = &registry;
    im.towns = std::move(towns);
    im.structures = std::move(structures);
    im.stone = im.find("stone", world::kAir);
    im.dirt = im.find("dirt", im.stone);
    im.grass = im.find("grass", im.dirt);
    im.water = im.find("water");
    im.lava = im.find("lava", im.find("hellrock", im.stone));
    im.sand = im.find("sand", im.dirt);
    im.deepstone = im.find("deepstone", im.stone);
    im.hellrock = im.find("hellrock", im.stone);
    im.obsidian = im.find("obsidian", im.hellrock);
    im.ash = im.find("ash", im.hellrock);
    im.bone = im.find("bone", im.stone);
    im.brimstone = im.find("brimstone", im.hellrock);
    im.snow = im.find("snow", im.stone);
    im.podzol = im.find("podzol", im.dirt);
    im.redSand = im.find("red_sand", im.sand);
    im.terracotta = im.find("terracotta", im.stone);
    im.orangeTerracotta = im.find("orange_terracotta", im.terracotta);
    im.whiteTerracotta = im.find("white_terracotta", im.terracotta);
    im.brownTerracotta = im.find("brown_terracotta", im.terracotta);
    im.oakLog = im.find("oak_log", im.stone);
    im.birchLog = im.find("birch_log", im.oakLog);
    im.pinkPetals = im.find("pink_petals");
    im.allium = im.find("allium");
    im.fern = im.find("fern");
    im.dryGrass = im.find("dry_grass");
    im.deadBush = im.find("dead_bush");
    im.pumpkin = im.find("pumpkin");
    im.jadeOre = im.find("jade_ore", im.deepstone);
    im.copperOre = im.find("copper_ore", im.jadeOre);
    im.copperLantern = im.find("copper_lantern");
    im.chest = im.find("chest");

    im.candyGrass = im.find("candy_grass", im.grass);
    im.mintGrass = im.find("mint_grass", im.candyGrass);
    im.stripedMushroom = im.find("striped_mushroom");
    im.candyCap = im.find("candy_mushroom_block", im.dirt);
    im.stem = im.find("mushroom_stem", im.oakLog);
    im.sugarCrystal = im.find("sugar_crystal", im.stone);
    im.lavenderTerracotta = im.find("lavender_terracotta", im.whiteTerracotta);
    im.turquoiseTerracotta = im.find("turquoise_terracotta", im.terracotta);
    im.redLeaves = im.find("autumn_red_leaves", im.find("oak_leaves", im.dirt));
    im.goldLeaves = im.find("autumn_gold_leaves", im.redLeaves);
    im.copperLeaves = im.find("autumn_copper_leaves", im.redLeaves);
    im.leafLitter = im.find("leaf_litter");
    im.sunsetSand = im.find("sunset_sand", im.sand);
    im.roseGlass = im.find("rose_glass", im.find("glass", im.stone));
    im.amberGlass = im.find("amber_glass", im.roseGlass);
    im.violetGlass = im.find("violet_glass", im.roseGlass);
    im.travertine = im.find("travertine", im.stone);
    im.travertineAqua = im.find("travertine_aqua", im.travertine);
    im.travertineYellow = im.find("travertine_yellow", im.travertine);
    im.travertineRust = im.find("travertine_rust", im.travertine);
    im.calcite = im.find("calcite", im.stone);
    im.amethyst = im.find("amethyst_block", im.calcite);
    im.citrine = im.find("citrine_block", im.amethyst);
    im.roseQuartz = im.find("rose_quartz_block", im.amethyst);
    im.amethystCluster = im.find("amethyst_cluster");
    im.citrineCluster = im.find("citrine_cluster", im.amethystCluster);
    im.roseQuartzCluster = im.find("rose_quartz_cluster", im.amethystCluster);
    im.glowMycelium = im.find("glow_mycelium", im.dirt);
    im.glowshroomBlue = im.find("glowshroom_blue");
    im.glowshroomMagenta = im.find("glowshroom_magenta", im.glowshroomBlue);
    im.capBlue = im.find("glowshroom_cap_blue", im.dirt);
    im.capMagenta = im.find("glowshroom_cap_magenta", im.capBlue);
    im.packedIce = im.find("packed_ice", im.snow);
    im.bubbleIce = im.find("bubble_ice", im.packedIce);
    im.icicle = im.find("icicle");
    im.verdigrisBricks = im.find("verdigris_bricks", im.find("stone_bricks", im.stone));
    im.cutVerdigris = im.find("cut_verdigris", im.verdigrisBricks);
    im.verdigrisBlock = im.find("verdigris_block", im.verdigrisBricks);
    im.inkstone = im.find("inkstone", im.deepstone);
    im.inkVine = im.find("ink_vine");
    im.inkPool = im.find("ink_pool", im.inkstone);
    im.glowMoss = im.find("glow_moss");
    im.obsidianGlass = im.find("obsidian_glass", im.obsidian);
    im.moltenGlass = im.find("molten_glass", im.obsidianGlass);
    im.sulfurCrust = im.find("sulfur_crust", im.brimstone);
    im.sulfurVent = im.find("sulfur_vent", im.sulfurCrust);
}

DiscoveryPass::~DiscoveryPass() = default;

void DiscoveryPass::sitesIn(const worldgen::Generator& g, ivec3 lo, ivec3 hi, std::vector<Site>& out) const {
    const Impl& im = *m_impl;
    const DiscoveryParams& prm = m_params;
    const worldgen::GeneratorParams& gp = g.params();
    const i32 top = g.maxSurfaceHeight();
    auto keep = [&](std::optional<Site>&& s) {
        if (s && overlaps(s->lo, s->hi, lo, hi))
            out.push_back(*s);
    };
    // Surface areas: within their cell (with a margin), on the ground.
    if (hi.y >= gp.seaLevel - 16 && lo.y <= top + 32) {
        const i32 S = prm.surfaceCell;
        for (i32 cz = floorDiv(lo.z - 64, S); cz <= floorDiv(hi.z + 64, S); ++cz)
            for (i32 cx = floorDiv(lo.x - 64, S); cx <= floorDiv(hi.x + 64, S); ++cx)
                keep(im.memo(hashCombine(kSaltSurface ^ worldKey(g), hashIvec3(cx, 0, cz)),
                             [&] { return surfaceSite(im, prm, g, ivec2(cx, cz)); }));
    }
    // Geodes in the stone stratum.
    if (hi.y >= gp.deepStart && lo.y <= top) {
        const i32 S = prm.geodeCell, V = prm.geodeLayer;
        const i32 y0 = std::max(floorDiv(lo.y - 8, V), floorDiv(gp.deepStart, V));
        const i32 y1 = std::min(floorDiv(hi.y + 8, V), floorDiv(top, V));
        for (i32 cy = y0; cy <= y1; ++cy)
            for (i32 cz = floorDiv(lo.z - 8, S); cz <= floorDiv(hi.z + 8, S); ++cz)
                for (i32 cx = floorDiv(lo.x - 8, S); cx <= floorDiv(hi.x + 8, S); ++cx)
                    keep(geodeSite(prm, g, ivec3(cx, cy, cz)));
    }
    // Shallow caverns (stone stratum).
    if (hi.y >= gp.deepStart - 8 && lo.y <= gp.seaLevel) {
        const i32 S = prm.shallowCell;
        for (i32 cz = floorDiv(lo.z - 32, S); cz <= floorDiv(hi.z + 32, S); ++cz)
            for (i32 cx = floorDiv(lo.x - 32, S); cx <= floorDiv(hi.x + 32, S); ++cx)
                keep(im.memo(hashCombine(kSaltShallow ^ worldKey(g), hashIvec3(cx, 0, cz)),
                             [&] { return shallowSite(prm, g, ivec2(cx, cz)); }));
    }
    // Deep caverns.
    if (hi.y >= gp.hellStart && lo.y <= gp.deepStart) {
        const i32 S = prm.deepCell;
        for (i32 cz = floorDiv(lo.z - 32, S); cz <= floorDiv(hi.z + 32, S); ++cz)
            for (i32 cx = floorDiv(lo.x - 32, S); cx <= floorDiv(hi.x + 32, S); ++cx)
                keep(im.memo(hashCombine(kSaltDeep ^ worldKey(g), hashIvec3(cx, 0, cz)),
                             [&] { return deepSite(prm, g, ivec2(cx, cz)); }));
    }
    // Hell caverns: every circle but the ninth (the Hollow King's).
    const i32 T = gp.hellCircleThickness;
    const i32 hellBottom = gp.hellStart - 8 * T;
    if (hi.y >= hellBottom && lo.y <= gp.hellStart) {
        const i32 S = prm.hellCell;
        const i32 c0 = std::max(1, g.hellCircle(std::min(hi.y + 8, gp.hellStart - 1)));
        const i32 c1 = std::min(8, g.hellCircle(std::max(lo.y - 8, hellBottom)));
        for (i32 circle = c0; circle <= c1; ++circle)
            for (i32 cz = floorDiv(lo.z - 40, S); cz <= floorDiv(hi.z + 40, S); ++cz)
                for (i32 cx = floorDiv(lo.x - 40, S); cx <= floorDiv(hi.x + 40, S); ++cx)
                    keep(hellSite(prm, g, ivec2(cx, cz), circle));
    }
}

std::shared_ptr<const DiscoveryPass::Plan> DiscoveryPass::planFor(const worldgen::Generator& g, const Site& s) const {
    const Impl& im = *m_impl;
    const u64 key = hashCombine(s.key, worldKey(g));
    {
        const std::lock_guard lock(im.cacheMutex);
        if (auto it = im.cache.find(key); it != im.cache.end())
            return it->second;
    }
    auto plan = std::make_shared<const Plan>(buildPlan(im, g, s));
    const std::lock_guard lock(im.cacheMutex);
    if (im.cache.size() >= 64)
        im.cache.clear();
    im.cache.emplace(key, plan);
    return plan;
}

std::vector<DiscoveryInfo> DiscoveryPass::areasIn(const worldgen::Generator& g, ivec3 lo, ivec3 hi) const {
    std::vector<Site> sites;
    sitesIn(g, lo, hi, sites);
    std::vector<DiscoveryInfo> out;
    for (const Site& s : sites) {
        const std::shared_ptr<const Plan> p = planFor(g, s);
        if (overlaps(p->info.lo, p->info.hi, lo, hi))
            out.push_back(p->info);
    }
    return out;
}

std::optional<DiscoveryInfo> DiscoveryPass::areaAt(const worldgen::Generator& g, ivec3 v) const {
    std::vector<Site> sites;
    sitesIn(g, v, v, sites);
    for (const Site& s : sites) {
        const ivec3 d = v - s.centre;
        if (d.x * d.x + d.z * d.z > s.radius * s.radius)
            continue;
        if (isSurface(s.kind) ? (d.y < -8 || d.y > 30) : (d.y < -3 || d.y > s.height + 2))
            continue;
        if (s.kind == DiscoveryKind::GeodePocket && d.y * d.y + d.x * d.x + d.z * d.z > (s.radius + 1) * (s.radius + 1))
            continue;
        return planFor(g, s)->info;
    }
    return std::nullopt;
}

std::vector<ivec3> DiscoveryPass::surfaceDiscs(const worldgen::Generator& g, ivec2 lo, ivec2 hi) const {
    std::vector<ivec3> discs;
    const i32 S = m_params.surfaceCell;
    for (i32 cz = floorDiv(lo.y - 64, S); cz <= floorDiv(hi.y + 64, S); ++cz)
        for (i32 cx = floorDiv(lo.x - 64, S); cx <= floorDiv(hi.x + 64, S); ++cx)
            if (std::optional<Site> s = m_impl->memo(hashCombine(kSaltSurface ^ worldKey(g), hashIvec3(cx, 0, cz)),
                                                     [&] { return surfaceSite(*m_impl, m_params, g, ivec2(cx, cz)); }))
                discs.emplace_back(s->centre.x, s->centre.z, s->radius + 3);
    return discs;
}

void DiscoveryPass::apply(const worldgen::Generator& g, world::ChunkCoord coord, world::ChunkData& chunk) const {
    const ivec3 o = coord.origin();
    const ivec3 clo = o, chi = o + ivec3(world::kChunkSize - 1);
    std::vector<Site> sites;
    sitesIn(g, clo, chi, sites);
    if (sites.empty())
        return;
    const Impl& im = *m_impl;
    const u64 seed = g.hashAt(ivec3(0), kSaltVoxel);
    for (const Site& s : sites) {
        const std::shared_ptr<const Plan> plan = planFor(g, s);
        for (const Op& op : plan->ops) {
            if (!overlaps(op.lo, op.hi, clo, chi))
                continue;
            const ivec3 a = glm::max(op.lo, clo), b = glm::min(op.hi, chi);
            for (i32 y = a.y; y <= b.y; ++y)
                for (i32 z = a.z; z <= b.z; ++z)
                    for (i32 x = a.x; x <= b.x; ++x) {
                        const ivec3 p(x, y, z);
                        if (!op.inside(p))
                            continue;
                        const ivec3 local = p - o;
                        if (op.mode != Mode::Set) {
                            const BlockId was = chunk.get(local);
                            if (op.mode == Mode::Rock ? (was == world::kAir || im.fluid(was)) : im.solid(was))
                                continue;
                        }
                        chunk.set(local, op.mat.mixed() ? op.mat.pick(voxelHash(seed, p)) : op.mat.a);
                    }
        }
    }
}

void DiscoveryPass::chestsInChunk(const worldgen::Generator& g, world::ChunkCoord coord,
                                  std::vector<sim::GeneratedChest>& out) const {
    const ivec3 o = coord.origin();
    for (const DiscoveryInfo& a : areasIn(g, o, o + ivec3(world::kChunkSize - 1)))
        for (const sim::GeneratedChest& c : a.chests)
            if (world::chunkOf(c.voxel) == coord)
                out.push_back(c);
}

ReservedGround worldReservedGround(std::shared_ptr<const TownPass> towns, std::shared_ptr<const StructurePass> structures,
                                   std::shared_ptr<const DiscoveryPass> discoveries) {
    ReservedGround base = worldReservedGround(std::move(towns), std::move(structures));
    return [base = std::move(base), discoveries = std::move(discoveries)](const worldgen::Generator& g, ivec2 lo, ivec2 hi) {
        std::vector<ivec3> discs = base(g, lo, hi);
        if (discoveries)
            for (const ivec3& d : discoveries->surfaceDiscs(g, lo, hi))
                discs.push_back(d);
        return discs;
    };
}

sim::GeneratedChestSource discoveryChestSource(std::shared_ptr<const DiscoveryPass> discoveries) {
    return [d = std::move(discoveries)](const worldgen::Generator& g, world::ChunkCoord c,
                                        std::vector<sim::GeneratedChest>& out) { d->chestsInChunk(g, c, out); };
}

// ---- watcher --------------------------------------------------------------------

DiscoveryWatcher::DiscoveryWatcher(std::shared_ptr<const DiscoveryPass> discoveries, const world::BlockRegistry& registry)
    : m_discoveries(std::move(discoveries)) {
    m_vent = registry.find("sulfur_vent").value_or(kInvalidBlock);
    m_molten = registry.find("molten_glass").value_or(kInvalidBlock);
}

void DiscoveryWatcher::update(sim::Sim& sim, f32 dt) {
    if (!m_discoveries)
        return;
    constexpr f32 kInterval = 1.0f;
    const worldgen::Generator& g = sim.generator();
    const world::World& w = sim.world();
    std::unordered_set<u32> present;
    for (const sim::PlayerInfo& pl : sim.players()) {
        present.insert(pl.id);
        PlayerState& st = m_players[pl.id];
        st.untilCheck -= dt;
        if (st.untilCheck > 0.0f)
            continue;
        st.untilCheck = kInterval;
        if (pl.health == 0 || pl.mode == world::GameMode::Spectator)
            continue;
        const ivec3 feet = world::voxelAt(pl.move.position + vec3(0.0f, 0.1f, 0.0f));
        const std::optional<DiscoveryInfo> area = m_discoveries->areaAt(g, feet);
        if (!area)
            continue;
        const u64 id = hashCombine(static_cast<u64>(area->kind), hashIvec3(area->centre.x, area->centre.y, area->centre.z));
        if (st.found.insert(id).second)
            sim.say({net::ChatKind::System, net::kInvalidPlayer, pl.id, "",
                     std::format("You found the {}!", displayName(area->kind))});
        if (pl.mode == world::GameMode::Creative)
            continue;
        if (area->kind == DiscoveryKind::SulfurFlats && m_vent != kInvalidBlock) {
            // Fumes within 3 m of a vent poison anyone who has to breathe them.
            bool fumes = false;
            for (i32 y = -2; y <= 2 && !fumes; ++y)
                for (i32 z = -3; z <= 3 && !fumes; ++z)
                    for (i32 x = -3; x <= 3 && !fumes; ++x)
                        fumes = w.getBlock(feet + ivec3(x, y, z)) == m_vent;
            if (fumes && !pl.effects.has(items::EffectType::WaterBreathing)) {
                sim.applyEffect(pl.entity, {items::EffectType::Poison, 0, 3.0f, 1.0f});
                if (!st.warnedFumes) {
                    st.warnedFumes = true;
                    sim.say({net::ChatKind::System, net::kInvalidPlayer, pl.id, "",
                             "The sulfur fumes burn your lungs. A potion of water breathing would keep them out."});
                }
            }
        }
        if (area->kind == DiscoveryKind::ObsidianGlassworks && m_molten != kInvalidBlock &&
            w.getBlock(world::voxelAt(pl.move.position - vec3(0.0f, 0.2f, 0.0f))) == m_molten &&
            !pl.effects.has(items::EffectType::FireResistance)) {
            sim.damagePlayer(pl.id, 1, creatures::DamageCause::Fire);
            if (!st.warnedHeat) {
                st.warnedHeat = true;
                sim.say({net::ChatKind::System, net::kInvalidPlayer, pl.id, "",
                         "The molten glass is scorching hot! Fire resistance would protect your feet."});
            }
        }
    }
    std::erase_if(m_players, [&](const auto& kv) { return !present.contains(kv.first); });
}

} // namespace dc::game
