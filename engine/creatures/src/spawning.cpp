// Spawn rules: pick a random spot of the right kind (open ground, a water
// column, a cave floor, a lava pool) around a player, then pick a weighted
// archetype whose rules match that spot (stratum, ground block, depth, sky,
// nearby reef blocks).

#include <algorithm>
#include <cmath>

#include "dc/world/day_cycle.hpp"
#include "dc/world/light.hpp"
#include "internal.hpp"

namespace dc::creatures::detail {
namespace {

constexpr i32 kSkyCheck = 24;   // open air this high above = sky

bool hasSky(const Env& w, ivec3 cell) { return openSky(w, cell); }
// Covered: a solid block within kSkyCheck above.
bool hasCover(const Env& w, ivec3 cell) { return !hasSky(w, cell); }

bool nameMatches(std::string_view block, const std::vector<std::string>& names) {
    for (const std::string& n : names)
        if (block == n || (block.size() > n.size() && block.substr(0, n.size()) == n && block[n.size()] == '_'))
            return true;
    return false;
}

bool near(const Env& w, ivec3 cell, const std::vector<std::string>& names) {
    const world::BlockRegistry& reg = w.world.registry();
    for (i32 dy = -3; dy <= 2; ++dy)
        for (i32 dz = -4; dz <= 4; ++dz)
            for (i32 dx = -4; dx <= 4; ++dx) {
                const std::string_view name = reg.info(w.world.getBlock(cell + ivec3(dx, dy, dz))).name;
                for (const std::string& n : names)
                    if (name.find(n) != std::string_view::npos)
                        return true;
            }
    return false;
}

struct Candidate {
    ivec3 cell{0};       // where the creature's feet go
    ivec3 floor{0};      // the block below (or the sea/lava floor)
    i32 depth = 0;       // fluid depth for swimmers
};

std::optional<Candidate> groundSpot(const Env& w, ivec3 col, i32 top, i32 bottom) {
    for (i32 y = top; y >= bottom; --y) {
        const ivec3 c(col.x, y, col.z);
        if (w.at(c) == Medium::Air && w.at(c + ivec3(0, 1, 0)) == Medium::Air && w.at(c - ivec3(0, 1, 0)) == Medium::Solid)
            return Candidate{c, c - ivec3(0, 1, 0), 0};
    }
    return std::nullopt;
}

std::optional<Candidate> fluidSpot(const Env& w, ivec3 col, i32 top, i32 bottom, Medium fluid) {
    for (i32 y = top; y >= bottom; --y) {
        const ivec3 c(col.x, y, col.z);
        if (w.at(c) != fluid)
            continue;
        // Measure the column: c is its top; go down to the floor.
        i32 depth = 0;
        ivec3 f = c;
        while (w.at(f) == fluid && depth < 64) {
            f.y -= 1;
            ++depth;
        }
        const ivec3 mid(c.x, c.y - depth / 2, c.z);
        return Candidate{mid, f, depth};
    }
    return std::nullopt;
}

// The spot's light, worked out once per candidate and only when a rule asks.
struct LightProbe {
    const Env& w;
    ivec3 cell;
    f32 daylight;
    i32 value = -1;
    u32 get() {
        if (value < 0)
            value = static_cast<i32>(spawnLight(w, cell, daylight));
        return static_cast<u32>(value);
    }
};

bool ruleMatches(const Env& w, const worldgen::Generator* gen, const SpawnRule& r, const Candidate& c,
                 LightProbe& light) {
    if (r.nightOnly && light.daylight >= kNightDaylight)
        return false;
    if (c.cell.y < r.minY || c.cell.y > r.maxY)
        return false;
    if (!r.strata.empty() && gen) {
        worldgen::Stratum s = gen->stratumAt(c.cell.y);
        if (s == worldgen::Stratum::Sky) // hilltops and anything built above the surface band
            s = worldgen::Stratum::Surface;
        if (std::find(r.strata.begin(), r.strata.end(), s) == r.strata.end())
            return false;
    }
    if (c.depth < r.minDepth)
        return false;
    if (!r.biomes.empty() && gen) {
        const worldgen::Biome b = gen->biomeAt(c.floor.x, c.floor.z, c.floor.y);
        if (std::find(r.biomes.begin(), r.biomes.end(), b) == r.biomes.end())
            return false;
    }
    if (!r.groundBlocks.empty() &&
        !nameMatches(w.world.registry().info(w.world.getBlock(c.floor)).name, r.groundBlocks))
        return false;
    if (r.needsSky && !hasSky(w, c.cell))
        return false;
    if (r.needsCover && !hasCover(w, c.cell))
        return false;
    if (!r.nearBlocks.empty() && !near(w, c.cell, r.nearBlocks))
        return false;
    if (r.maxLight < world::kMaxLight && light.get() > r.maxLight)
        return false;
    return true;
}

} // namespace

bool openSky(const Env& w, ivec3 cell) {
    for (i32 dy = 1; dy <= kSkyCheck; ++dy)
        if (w.at(cell + ivec3(0, dy, 0)) == Medium::Solid)
            return false;
    return true;
}

u32 spawnLight(const Env& w, ivec3 cell, f32 daylight) {
    u32 best = openSky(w, cell) ? world::effectiveSkyLight(world::kMaxLight, daylight) : 0u;
    constexpr i32 kReach = 8;
    const world::BlockRegistry& reg = w.world.registry();
    for (i32 dy = -kReach; dy <= kReach; ++dy)
        for (i32 dz = -kReach; dz <= kReach; ++dz) {
            const i32 yz = std::abs(dy) + std::abs(dz);
            if (yz > kReach)
                continue;
            for (i32 dx = -(kReach - yz); dx <= kReach - yz; ++dx) {
                const u32 e = reg.info(w.world.getBlock(cell + ivec3(dx, dy, dz))).lightEmission;
                const auto dist = static_cast<u32>(yz + std::abs(dx));
                if (e > dist && e - dist > best)
                    best = e - dist;
            }
        }
    return std::min(best, static_cast<u32>(world::kMaxLight));
}

std::optional<SpawnSpot> findSpawn(const Env& w, const worldgen::Generator* gen, const Catalog& catalog,
                                   SpawnCategory category, vec3 around, f32 minDist, f32 maxDist, Rng& rng,
                                   f32 daylight) {
    const f32 ang = rng.range(0.0f, 6.2831853f);
    const f32 dist = rng.range(minDist, maxDist);
    const ivec3 col(glm::floor(around + vec3(std::cos(ang) * dist, 0.0f, std::sin(ang) * dist)));
    const i32 py = static_cast<i32>(std::floor(around.y));

    std::optional<Candidate> spot;
    switch (category) {
    case SpawnCategory::Ground: spot = groundSpot(w, col, py + 24, py - 24); break;
    case SpawnCategory::Water: spot = fluidSpot(w, col, py + 16, py - 24, Medium::Water); break;
    case SpawnCategory::Lava: spot = fluidSpot(w, col, py + 12, py - 16, Medium::Lava); break;
    case SpawnCategory::Cave:
    case SpawnCategory::Monster: {
        const i32 y = py + rng.rangeInt(-16, 12);
        spot = groundSpot(w, ivec3(col.x, y, col.z), y, y - 16);
        break;
    }
    default: return std::nullopt;
    }
    if (!spot)
        return std::nullopt;

    // Weighted choice among the archetypes whose rules match.
    f32 total = 0.0f;
    struct Option {
        ArchetypeId id;
        const SpawnRule* rule;
        f32 cumulative;
    };
    Option options[32];
    usize n = 0;
    LightProbe light{w, spot->cell, daylight};
    for (usize i = 1; i < catalog.size() && n < std::size(options); ++i) {
        const ArchetypeDesc& a = catalog.get(static_cast<ArchetypeId>(i));
        for (const SpawnRule& r : a.spawns) {
            if (r.category != category || r.weight <= 0.0f || !ruleMatches(w, gen, r, *spot, light))
                continue;
            total += r.weight;
            options[n++] = {static_cast<ArchetypeId>(i), &r, total};
            break;
        }
    }
    if (n == 0)
        return std::nullopt;
    const f32 pick = rng.uniform() * total;
    const Option* chosen = &options[n - 1];
    for (usize i = 0; i < n; ++i)
        if (pick < options[i].cumulative) {
            chosen = &options[i];
            break;
        }
    SpawnSpot s;
    s.archetype = chosen->id;
    s.group = static_cast<u8>(rng.rangeInt(chosen->rule->groupMin, std::max(chosen->rule->groupMin, chosen->rule->groupMax)));
    const ArchetypeDesc& a = catalog.get(chosen->id);
    s.pos = vec3(spot->cell) + vec3(0.5f, 0.0f, 0.5f);
    if (isSwimmerLike(a))
        s.pos.y += 0.1f;
    if (!boxFree(w, s.pos, a.halfWidth, a.height))
        return std::nullopt;
    return s;
}

std::optional<vec3> groupSpot(const Env& w, const ArchetypeDesc& a, vec3 origin, Rng& rng) {
    const Medium med = homeMedium(a);
    for (int attempt = 0; attempt < 6; ++attempt) {
        const vec3 p = origin + vec3(rng.range(-2.5f, 2.5f), isSwimmerLike(a) ? rng.range(-1.0f, 1.0f) : 0.0f,
                                     rng.range(-2.5f, 2.5f));
        if (isSwimmerLike(a)) {
            if (w.at(p + vec3(0.0f, a.height * 0.5f, 0.0f)) == med && boxFree(w, p, a.halfWidth, a.height))
                return p;
            continue;
        }
        const ivec3 col(glm::floor(p));
        for (i32 dy = 2; dy >= -3; --dy) {
            const ivec3 c = col + ivec3(0, dy, 0);
            const vec3 at = vec3(c) + vec3(0.5f, 0.0f, 0.5f);
            if (w.walkable(c, shapeOf(a)) && w.at(c) == Medium::Air && boxFree(w, at, a.halfWidth, a.height))
                return at;
        }
    }
    return std::nullopt;
}

} // namespace dc::creatures::detail
