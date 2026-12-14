// The creature system: owns the EnTT registry and runs, each tick,
//   1. bookkeeping: which creatures are near a player (active) or far (frozen/despawn)
//   2. spawning (capped per player and category) and settlement villagers
//   3. thinking (staggered, at each archetype's rate) -> goals
//   4. path searches within the per-tick node budget
//   5. movement, hazards (lava, suffocation) and attacks
//   6. body collision: creatures push each other (and are pushed by players) apart
//   7. animation state for the client

#include "dc/creatures/system.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <unordered_map>
#include <unordered_set>

#include "dc/core/assert.hpp"
#include "dc/core/hash.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "internal.hpp"

namespace dc::creatures {
namespace detail {

u64 Rng::next() {
    state += 0x9E3779B97F4A7C15ull;
    u64 z = state;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}
f32 Rng::uniform() { return static_cast<f32>(next() >> 40) * (1.0f / 16777216.0f); }
f32 Rng::range(f32 lo, f32 hi) { return lo + (hi - lo) * uniform(); }
i32 Rng::rangeInt(i32 lo, i32 hi) {
    if (hi <= lo)
        return lo;
    return lo + static_cast<i32>(next() % static_cast<u64>(hi - lo + 1));
}

usize IVec3Hash::operator()(ivec3 v) const { return static_cast<usize>(hashIvec3(v.x, v.y, v.z)); }

WalkerShape shapeOf(const ArchetypeDesc& a) {
    WalkerShape s;
    s.heightCells = std::max(1, static_cast<i32>(std::ceil(a.height - 0.01f)));
    s.maxDrop = 3;
    s.canSwim = a.canSwim;
    return s;
}
bool isSwimmerLike(const ArchetypeDesc& a) {
    return a.locomotion == Locomotion::Swimmer || a.locomotion == Locomotion::Flier;
}
Medium homeMedium(const ArchetypeDesc& a) {
    if (a.locomotion == Locomotion::Swimmer)
        return a.breathes == Medium::Lava ? Medium::Lava : Medium::Water;
    return Medium::Air;
}

} // namespace detail

using namespace detail;

namespace {

constexpr u16 kDeathTicks = 20;
// DaylightReaction::Fade: after dawn each fading monster further than this
// from every player vanishes after kFadeSeconds on average.
constexpr f32 kFadeMinDistance = 24.0f;
constexpr f32 kFadeSeconds = 20.0f;
constexpr u32 kSettlementScanTicks = 40;
constexpr f32 kSettlementQueryRadius = 128.0f;
constexpr u32 kChickensPerSettlement = 3; // pecking round the plaza of every town
constexpr f32 kNeighbourCell = 4.0f;
// Schoolmates further than this lose each other (steering and goals).
constexpr f32 kSchoolRadius = 8.0f;
// Players as bodies for creature collision (matches world::MoveParams).
constexpr f32 kPlayerRadius = 0.3f;
constexpr f32 kPlayerHeight = 1.8f;

u64 cellKey(vec3 p) {
    const ivec3 c(glm::floor(p / kNeighbourCell));
    return hashIvec3(c.x, c.y, c.z);
}

Anim animFor(const ArchetypeDesc& a, const Motion& m, const Brain& b, const Vitals& v) {
    if (v.deadTicks > 0)
        return Anim::Dead;
    const f32 speed = glm::length(vec2(m.vel.x, m.vel.z));
    switch (a.locomotion) {
    case Locomotion::Swimmer:
        if (m.medium != homeMedium(a))
            return Anim::Hop; // flopping
        return b.behaviour == Behaviour::Hide ? Anim::Hide : Anim::Swim;
    case Locomotion::Flier:
        return b.behaviour == Behaviour::Roost && glm::length(m.vel) < 0.05f ? Anim::Roost : Anim::Fly;
    default: break;
    }
    if (b.behaviour == Behaviour::Hide)
        return Anim::Hide;
    if (b.behaviour == Behaviour::Attack)
        return Anim::Attack;
    if (b.behaviour == Behaviour::Sleep && !b.hasGoal && glm::length(vec2(m.vel.x, m.vel.z)) < 0.15f)
        return Anim::Sleep;
    if (m.medium == Medium::Water || m.medium == Medium::Lava)
        return Anim::Swim;
    if (a.locomotion == Locomotion::Hopper && (!m.onGround || speed > 0.2f))
        return Anim::Hop;
    if (speed > a.walkSpeed * 1.25f)
        return Anim::Run;
    if (speed > 0.15f)
        return Anim::Walk;
    if (b.behaviour == Behaviour::Graze)
        return Anim::Graze;
    if (b.behaviour == Behaviour::Socialize && b.hasLookAt)
        return Anim::Talk;
    return Anim::Idle;
}

} // namespace

struct CreatureSystem::Impl {
    Impl(CreatureEnv e, const CreatureConfig& c)
        : env(std::move(e)), config(c), catalog(c.catalog ? *c.catalog : defaultCatalog()),
          media(env.world->registry()), w{*env.world, media} {
        rng.state = mix64(env.seed ^ 0xC2EA7u);
    }

    CreatureEnv env;
    CreatureConfig config;
    const Catalog& catalog;
    MediumTable media;
    Env w;
    entt::registry reg;
    std::unordered_map<net::EntityId, entt::entity> byId;
    std::vector<net::EntityId> despawned;
    std::deque<net::EntityId> pathQueue;
    Pathfinder pathfinder;
    Rng rng;
    CreatureStats stats;
    net::Tick tick = 0;
    f32 daylight = 1.0f;     // this tick's CreatureEnv::daylight
    std::unordered_map<ivec3, SettlementRecord, IVec3Hash> settlements;

    // Per tick scratch.
    std::vector<std::pair<u64, entt::entity>> grid; // sorted by cell key
    std::vector<Neighbour> neighbours;
    std::vector<entt::entity> doomed;
    std::vector<Death> deaths; // since the last drainDeaths()
    std::vector<Body> bodies;
    std::vector<entt::entity> bodyOwners; // creature per body; players come last
    std::vector<vec2> pushes;
    BodyScratch bodyScratch;

    net::EntityId create(ArchetypeId archetype, vec3 pos, u8 variant, SpawnCategory category) {
        if (archetype == kNoArchetype || archetype >= catalog.size() || !env.allocateId)
            return net::kInvalidEntity;
        const ArchetypeDesc& a = catalog.get(archetype);
        const net::EntityId id = env.allocateId();
        const entt::entity e = reg.create();
        Identity& ident = reg.emplace<Identity>(e);
        ident.id = id;
        ident.archetype = archetype;
        ident.category = category;
        ident.variant = a.model.palettes.empty() ? 0 : static_cast<u8>(variant % a.model.palettes.size());
        Motion& m = reg.emplace<Motion>(e);
        m.pos = pos;
        Brain& b = reg.emplace<Brain>(e);
        b.rng.state = mix64(env.seed ^ (static_cast<u64>(id) << 20) ^ 0xB4A1u);
        m.yaw = b.rng.range(-3.14159f, 3.14159f);
        b.nextThink = tick + static_cast<net::Tick>(b.rng.rangeInt(0, 10));
        Vitals& v = reg.emplace<Vitals>(e);
        v.health = v.maxHealth = std::max<u16>(1, a.maxHealth);
        reg.emplace<Nav>(e);
        m.medium = w.at(m.pos + vec3(0.0f, a.height * 0.5f, 0.0f));
        byId[id] = e;
        ++stats.spawnedTotal;
        return id;
    }

    void destroy(entt::entity e) {
        const Identity& ident = reg.get<Identity>(e);
        despawned.push_back(ident.id);
        byId.erase(ident.id);
        if (const Home* h = reg.try_get<Home>(e)) {
            auto it = settlements.find(h->settlement);
            if (it != settlements.end()) {
                std::erase(it->second.villagers, ident.id);
                if (it->second.villagers.empty())
                    settlements.erase(it); // repopulates when a player comes back
            }
        }
        reg.destroy(e);
        ++stats.despawnedTotal;
    }

    void kill(entt::entity e) {
        Vitals& v = reg.get<Vitals>(e);
        if (v.deadTicks == 0)
            v.deadTicks = 1;
    }

    bool hurt(entt::entity e, u16 amount, vec3 from, DamageCause cause = DamageCause::Generic,
              net::PlayerId attacker = net::kInvalidPlayer) {
        Vitals& v = reg.get<Vitals>(e);
        if (v.deadTicks > 0)
            return true;
        v.health = amount >= v.health ? 0 : static_cast<u16>(v.health - amount);
        if (cause != DamageCause::Fire) { // burning in the sun is no reason to charge a player
            v.panic = 3.0f;
            v.panicFrom = from;
        }
        if (attacker != net::kInvalidPlayer)
            v.lastAttacker = attacker;
        reg.get<Brain>(e).nextThink = tick; // react now
        if (v.health == 0) {
            kill(e);
            const Identity& ident = reg.get<Identity>(e);
            deaths.push_back({ident.id, ident.archetype, reg.get<Motion>(e).pos, cause, attacker});
        }
        return true;
    }

    // Damage plus a shove away from the blow; the creature staggers briefly.
    bool hitCreature(entt::entity e, const Hit& h) {
        if (reg.get<Vitals>(e).deadTicks > 0)
            return false;
        const ArchetypeDesc& a = catalog.get(reg.get<Identity>(e).archetype);
        Motion& m = reg.get<Motion>(e);
        hurt(e, h.amount, h.from, h.cause, h.attacker);
        const f32 kb = h.knockback * (1.0f - std::clamp(a.knockbackResistance, 0.0f, 1.0f));
        if (kb > 0.0f) {
            vec3 dir = m.pos - h.from;
            dir.y = 0.0f;
            const f32 len = glm::length(dir);
            dir = len > 1e-4f ? dir / len : vec3(std::sin(m.yaw), 0.0f, std::cos(m.yaw));
            m.vel = vec3(dir.x * kb, isSwimmerLike(a) ? 0.0f : std::min(2.0f + kb * 0.35f, 6.0f), dir.z * kb);
            m.onGround = false;
            Vitals& v = reg.get<Vitals>(e);
            v.stagger = std::max(v.stagger, 0.3f);
        }
        return true;
    }

    void buildGrid() {
        grid.clear();
        for (auto [e, m] : reg.view<Motion>().each())
            grid.emplace_back(cellKey(m.pos), e);
        std::sort(grid.begin(), grid.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    }

    // Guardians: the nearest live monster within sense range that is inside
    // the guardian's town (its home radius plus a margin), or nothing.
    void findPrey(entt::entity self, const ArchetypeDesc& a, const Motion& m, const Home* home, ThinkContext& ctx) {
        f32 best = a.senseRadius;
        for (auto [e, ident, om, ov] : reg.view<Identity, Motion, Vitals>().each()) {
            if (e == self || ov.deadTicks > 0 || catalog.get(ident.archetype).kind != net::EntityKind::Monster)
                continue;
            if (home && glm::distance(vec2(om.pos.x, om.pos.z), vec2(home->pos.x, home->pos.z)) > home->radius + 8.0f)
                continue;
            const f32 d = glm::distance(om.pos, m.pos);
            if (d < best) {
                best = d;
                ctx.prey = ident.id;
                ctx.preyPos = om.pos;
            }
        }
    }

    // Creatures within radius (any archetype unless `only` is set), excluding self.
    void gather(entt::entity self, vec3 pos, f32 radius, ArchetypeId only, std::vector<Neighbour>& out) {
        out.clear();
        const ivec3 c(glm::floor(pos / kNeighbourCell));
        for (i32 dz = -1; dz <= 1; ++dz)
            for (i32 dy = -1; dy <= 1; ++dy)
                for (i32 dx = -1; dx <= 1; ++dx) {
                    const u64 key = hashIvec3(c.x + dx, c.y + dy, c.z + dz);
                    auto it = std::lower_bound(grid.begin(), grid.end(), key,
                                               [](const auto& a, u64 k) { return a.first < k; });
                    for (; it != grid.end() && it->first == key; ++it) {
                        if (it->second == self)
                            continue;
                        if (only != kNoArchetype && reg.get<Identity>(it->second).archetype != only)
                            continue;
                        const Motion& o = reg.get<Motion>(it->second);
                        if (glm::distance(o.pos, pos) <= radius && out.size() < 16)
                            out.push_back({o.pos, o.vel});
                    }
                }
    }

    void spawnNatural(std::span<const Observer> players) {
        if (players.empty() || reg.storage<Identity>().size() >= config.maxCreatures)
            return;
        // Counts per category around each player.
        std::vector<std::array<u32, kSpawnCategoryCount>> counts(players.size());
        const f32 r2 = config.spawnMaxDistance * config.spawnMaxDistance * 2.25f;
        for (auto [e, ident, m] : reg.view<Identity, Motion>().each())
            for (usize i = 0; i < players.size(); ++i) {
                const vec3 d = m.pos - players[i].position;
                if (glm::dot(d, d) < r2)
                    ++counts[i][static_cast<usize>(ident.category)];
            }
        for (u32 attempt = 0; attempt < config.spawnAttemptsPerTick; ++attempt) {
            const usize pi = static_cast<usize>(rng.rangeInt(0, static_cast<i32>(players.size()) - 1));
            // A category with room, chosen at random so every pool fills.
            SpawnCategory open[kSpawnCategoryCount];
            usize n = 0;
            for (usize c = 1; c < kSpawnCategoryCount; ++c)
                if (c != static_cast<usize>(SpawnCategory::Settlement) && counts[pi][c] < config.capPerPlayer[c])
                    open[n++] = static_cast<SpawnCategory>(c);
            if (n == 0)
                continue;
            const SpawnCategory cat = open[static_cast<usize>(rng.rangeInt(0, static_cast<i32>(n) - 1))];
            const std::optional<SpawnSpot> spot = findSpawn(w, env.generator, catalog, cat, players[pi].position,
                                                            config.spawnMinDistance, config.spawnMaxDistance, rng,
                                                            daylight);
            if (!spot)
                continue;
            bool tooClose = false;
            for (const Observer& o : players)
                tooClose |= glm::distance(o.position, spot->pos) < config.spawnMinDistance * 0.75f;
            if (tooClose)
                continue;
            const ArchetypeDesc& a = catalog.get(spot->archetype);
            const u8 variant = static_cast<u8>(rng.rangeInt(0, 255));
            for (u8 g = 0; g < spot->group; ++g) {
                vec3 pos = spot->pos;
                if (g > 0) {
                    const std::optional<vec3> p = groupSpot(w, a, spot->pos, rng);
                    if (!p)
                        continue;
                    pos = *p;
                }
                // Herds share a look; schools of reef fish mix a little.
                const u8 v = a.schools && rng.uniform() < 0.3f ? static_cast<u8>(rng.rangeInt(0, 255)) : variant;
                create(spot->archetype, pos, v, cat);
                ++counts[pi][static_cast<usize>(cat)];
            }
        }
    }

    void populateSettlements(std::span<const Observer> players) {
        if (!env.settlements || players.empty() || tick % kSettlementScanTicks != 0)
            return;
        const std::optional<ArchetypeId> villager = catalog.find("villager");
        if (!villager)
            return;
        const std::optional<ArchetypeId> chicken = catalog.find("chicken");
        const std::optional<ArchetypeId> guardian = catalog.find("moss_guardian");
        for (const Observer& o : players) {
            const ivec2 xz(static_cast<i32>(std::floor(o.position.x)), static_cast<i32>(std::floor(o.position.z)));
            for (Settlement& s : env.settlements->settlementsNear(xz, static_cast<i32>(kSettlementQueryRadius))) {
                if (settlements.contains(s.centre) || !env.world->hasChunk(world::chunkOf(s.centre)))
                    continue;
                if (glm::distance(vec3(s.centre), o.position) > config.activeRadius)
                    continue;
                std::vector<ivec3> homes;
                for (const SettlementPoi& p : s.pois)
                    if (p.kind == PoiKind::Door)
                        homes.push_back(p.pos);
                if (homes.empty())
                    homes.assign(3, s.centre + ivec3(0, 1, 0));
                if (homes.size() > config.maxVillagersPerSettlement)
                    homes.resize(config.maxVillagersPerSettlement);
                SettlementRecord rec;
                rec.data = std::move(s);
                // Consecutive variants from a random start: every house a
                // different townsperson until the town has them all.
                const i32 looks = std::max<i32>(1, static_cast<i32>(catalog.get(*villager).model.palettes.size()));
                i32 nextVariant = rng.rangeInt(0, looks - 1);
                for (const ivec3& h : homes) {
                    if (!env.world->hasChunk(world::chunkOf(h)))
                        continue;
                    const vec3 pos = vec3(h) + vec3(0.5f, 0.0f, 0.5f);
                    const net::EntityId id =
                        create(*villager, pos, static_cast<u8>(nextVariant), SpawnCategory::Settlement);
                    nextVariant = (nextVariant + 1) % looks;
                    if (id == net::kInvalidEntity)
                        continue;
                    Home& home = reg.emplace<Home>(byId[id]);
                    home.pos = pos;
                    home.settlement = rec.data.centre;
                    home.radius = static_cast<f32>(std::max(8, rec.data.radius));
                    rec.villagers.push_back(id);
                }
                // A few chickens peck around the plaza (homed there, counted
                // with the villagers so they respawn with the town).
                const ivec3 plaza = rec.data.centre + ivec3(0, 1, 0);
                if (chicken && env.world->hasChunk(world::chunkOf(plaza))) {
                    for (u32 i = 0; i < kChickensPerSettlement; ++i) {
                        const vec3 pos = vec3(plaza) + vec3(0.5f + static_cast<f32>(rng.rangeInt(-3, 3)), 0.0f,
                                                            0.5f + static_cast<f32>(rng.rangeInt(-3, 3)));
                        const net::EntityId id = create(*chicken, pos, 0, SpawnCategory::Settlement);
                        if (id == net::kInvalidEntity)
                            continue;
                        Home& home = reg.emplace<Home>(byId[id]);
                        home.pos = pos;
                        home.settlement = rec.data.centre;
                        home.radius = 10.0f;
                        rec.villagers.push_back(id);
                    }
                }
                // One guardian keeps the town, homed on the plaza (counted with
                // the villagers so it comes back with the town).
                if (guardian && env.world->hasChunk(world::chunkOf(plaza))) {
                    const i32 stones =
                        std::max<i32>(1, static_cast<i32>(catalog.get(*guardian).model.palettes.size()));
                    const vec3 pos = vec3(plaza) + vec3(2.5f, 0.0f, 2.5f);
                    const net::EntityId id = create(*guardian, pos, static_cast<u8>(rng.rangeInt(0, stones - 1)),
                                                    SpawnCategory::Settlement);
                    if (id != net::kInvalidEntity) {
                        Home& home = reg.emplace<Home>(byId[id]);
                        home.pos = vec3(plaza) + vec3(0.5f, 0.0f, 0.5f);
                        home.settlement = rec.data.centre;
                        home.radius = static_cast<f32>(std::max(8, rec.data.radius));
                        rec.villagers.push_back(id);
                    }
                }
                if (!rec.villagers.empty())
                    settlements.emplace(rec.data.centre, std::move(rec));
            }
        }
    }

    // Pushes overlapping creatures apart, and out of players (who do not move).
    void separateBodies(std::span<const Observer> players) {
        bodies.clear();
        bodyOwners.clear();
        for (auto [e, ident, m, v] : reg.view<Identity, Motion, Vitals>(entt::exclude<Frozen>).each()) {
            if (v.deadTicks > 0)
                continue;
            const ArchetypeDesc& a = catalog.get(ident.archetype);
            Body b;
            b.pos = m.pos;
            b.radius = a.bodyRadius > 0.0f ? a.bodyRadius : a.halfWidth;
            b.height = a.height;
            b.mass = std::max(1e-3f, a.halfWidth * a.halfWidth * a.height);
            const vec2 hv(m.vel.x, m.vel.z);
            const f32 speed = glm::length(hv);
            b.heading = speed > 0.1f ? hv / speed : vec2(0.0f);
            bodies.push_back(b);
            bodyOwners.push_back(e);
        }
        if (bodies.empty())
            return;
        for (const Observer& o : players) {
            Body b;
            b.pos = o.position;
            b.radius = kPlayerRadius;
            b.height = kPlayerHeight;
            b.mass = 0.0f;
            bodies.push_back(b);
        }
        resolveOverlaps(bodies, pushes, bodyScratch);
        for (usize i = 0; i < bodyOwners.size(); ++i) {
            const vec2 p = pushes[i];
            if (p.x == 0.0f && p.y == 0.0f)
                continue;
            const entt::entity e = bodyOwners[i];
            Motion& m = reg.get<Motion>(e);
            const ArchetypeDesc& a = catalog.get(reg.get<Identity>(e).archetype);
            const vec3 before = m.pos;
            vec3 vel = m.vel;
            bool onGround = m.onGround, blocked = false;
            moveBox(w, m.pos, vel, a.halfWidth, a.height, vec3(p.x, 0.0f, p.y), onGround, blocked);
            // Fish and bats are never shoved out of the water or air they live in.
            if (isSwimmerLike(a) && w.at(m.pos + vec3(0.0f, a.height * 0.5f, 0.0f)) != m.medium)
                m.pos = before;
        }
    }

    void tickAll(net::Tick now, f32 dt, std::span<const Observer> players) {
        tick = now;
        daylight = env.daylight ? std::clamp(env.daylight(), 0.0f, 1.0f) : 1.0f;
        stats.thinks = stats.pathSearches = stats.pathNodes = stats.frozen = 0;

        // 1. Active, frozen or gone.
        doomed.clear();
        const f32 active2 = config.activeRadius * config.activeRadius;
        const f32 despawn2 = config.despawnRadius * config.despawnRadius;
        for (auto [e, ident, m, v] : reg.view<Identity, Motion, Vitals>().each()) {
            f32 best = std::numeric_limits<f32>::max();
            for (const Observer& o : players) {
                const vec3 d = m.pos - o.position;
                best = std::min(best, glm::dot(d, d));
            }
            const bool loaded = env.world->hasChunk(world::chunkOf(ivec3(glm::floor(m.pos))));
            if (best > despawn2 || !loaded || (v.deadTicks > 0 && v.deadTicks >= kDeathTicks)) {
                doomed.push_back(e);
                continue;
            }
            // Dawn: fading night monsters melt away a few at a time, never in front of a player.
            if (daylight > 0.5f && v.deadTicks == 0 && best > kFadeMinDistance * kFadeMinDistance &&
                catalog.get(ident.archetype).daylight == DaylightReaction::Fade &&
                rng.uniform() < dt / kFadeSeconds) {
                doomed.push_back(e);
                continue;
            }
            if (best > active2)
                reg.emplace_or_replace<Frozen>(e);
            else
                reg.remove<Frozen>(e);
        }
        for (entt::entity e : doomed)
            destroy(e);

        // 2. Spawning.
        spawnNatural(players);
        populateSettlements(players);
        buildGrid();

        // 3. Think.
        for (auto [e, ident, m, b, v, nav] : reg.view<Identity, Motion, Brain, Vitals, Nav>(entt::exclude<Frozen>).each()) {
            if (v.deadTicks > 0)
                continue;
            const ArchetypeDesc& a = catalog.get(ident.archetype);
            b.behaviourTime = std::max(0.0f, b.behaviourTime - dt);
            v.panic = std::max(0.0f, v.panic - dt);
            const bool idleDone = !b.hasGoal && b.behaviourTime <= 0.0f;
            if (now < b.nextThink && !idleDone)
                continue;
            const auto interval = static_cast<net::Tick>(std::max(1.0f, std::round(30.0f / std::max(0.5f, a.thinkHz))));
            b.nextThink = now + interval;
            ++stats.thinks;
            const Home* home = reg.try_get<Home>(e);
            const SettlementRecord* settlement = nullptr;
            if (home) {
                auto it = settlements.find(home->settlement);
                if (it != settlements.end())
                    settlement = &it->second;
            }
            gather(e, m.pos, 12.0f, a.temperament == Temperament::Villager || a.schools ? ident.archetype : kNoArchetype,
                   neighbours);
            ThinkContext ctx{w, a, players, neighbours, settlement, home, dt};
            ctx.daylight = daylight;
            if (a.temperament == Temperament::Guardian)
                findPrey(e, a, m, home, ctx);
            if (think(ctx, m, b, v)) {
                nav.path.clear();
                nav.next = 0;
                nav.progressTimer = 0.0f;
                nav.progressPos = m.pos;
                if (!isSwimmerLike(a)) {
                    nav.goalCell = ivec3(glm::floor(b.goal + vec3(0.0f, 0.01f, 0.0f)));
                    if (!nav.pending) {
                        nav.pending = true;
                        pathQueue.push_back(ident.id);
                    }
                }
            }
        }

        // 4. Path searches within the node budget.
        u32 budget = config.pathNodeBudgetPerTick;
        while (!pathQueue.empty() && budget > 0) {
            const net::EntityId id = pathQueue.front();
            pathQueue.pop_front();
            auto it = byId.find(id);
            if (it == byId.end())
                continue;
            const entt::entity e = it->second;
            Nav& nav = reg.get<Nav>(e);
            nav.pending = false;
            const Brain& b = reg.get<Brain>(e);
            if (!b.hasGoal)
                continue;
            const Motion& m = reg.get<Motion>(e);
            const ArchetypeDesc& a = catalog.get(reg.get<Identity>(e).archetype);
            PathRequest req;
            req.start = ivec3(glm::floor(m.pos + vec3(0.0f, 0.01f, 0.0f)));
            req.goal = nav.goalCell;
            req.shape = shapeOf(a);
            req.maxNodes = std::min(budget, config.pathNodesPerSearch);
            PathResult r = pathfinder.find(*env.world, media, req);
            budget -= std::min(budget, std::max<u32>(r.nodesExpanded, 1));
            ++stats.pathSearches;
            stats.pathNodes += r.nodesExpanded;
            nav.path = std::move(r.cells);
            nav.next = 0;
            if (nav.path.empty())
                reg.get<Brain>(e).hasGoal = false; // unreachable: think again soon
        }
        stats.pathQueue = static_cast<u32>(pathQueue.size());

        // 5. Move, hazards, attacks.
        for (auto [e, ident, m, b, v, nav] : reg.view<Identity, Motion, Brain, Vitals, Nav>().each()) {
            const ArchetypeDesc& a = catalog.get(ident.archetype);
            if (reg.all_of<Frozen>(e)) {
                ++stats.frozen;
                continue;
            }
            if (v.deadTicks > 0) {
                ++v.deadTicks;
                b.anim = Anim::Dead;
                m.vel = vec3(0.0f, std::max(m.vel.y - 28.0f * dt, -20.0f), 0.0f);
                if (!isSwimmerLike(a))
                    moveBox(w, m.pos, m.vel, a.halfWidth, a.height, m.vel * dt, m.onGround, m.blocked);
                continue;
            }
            if (v.stagger > 0.0f) {
                // Knocked back: fly and slide with the blow, no steering.
                v.stagger = std::max(0.0f, v.stagger - dt);
                if (isSwimmerLike(a)) {
                    m.vel *= std::max(0.0f, 1.0f - 4.0f * dt);
                    const vec3 next = m.pos + m.vel * dt;
                    if (boxFree(w, next, a.halfWidth, a.height))
                        m.pos = next;
                } else {
                    m.vel.y = std::max(m.vel.y - 28.0f * dt, -20.0f);
                    if (m.onGround) {
                        m.vel.x *= std::max(0.0f, 1.0f - 8.0f * dt);
                        m.vel.z *= std::max(0.0f, 1.0f - 8.0f * dt);
                    }
                    moveBox(w, m.pos, m.vel, a.halfWidth, a.height, m.vel * dt, m.onGround, m.blocked);
                }
                b.anim = Anim::Hurt;
                continue;
            }
            neighbours.clear();
            if (a.schools)
                gather(e, m.pos, kSchoolRadius, ident.archetype, neighbours);
            moveCreature(w, a, m, b, nav, neighbours, dt);

            // Stuck on the way: drop the path so the next think picks something reachable.
            if (b.hasGoal && !isSwimmerLike(a)) {
                nav.progressTimer += dt;
                if (nav.progressTimer > 2.0f) {
                    if (glm::distance(nav.progressPos, m.pos) < 0.4f) {
                        b.hasGoal = false;
                        nav.path.clear();
                        b.nextThink = now;
                    }
                    nav.progressTimer = 0.0f;
                    nav.progressPos = m.pos;
                }
            }

            // Hazards.
            v.hazardTimer = std::max(0.0f, v.hazardTimer - dt);
            const bool inLava = m.medium == Medium::Lava || m.feetMedium == Medium::Lava;
            // Air breathers float rather than drown (for now); fish suffocate on land.
            const bool breathing = a.breathes == Medium::Air || m.medium == a.breathes;
            v.outOfMedium = breathing ? 0.0f : v.outOfMedium + dt;
            if (inLava && !a.fireproof && v.hazardTimer <= 0.0f) {
                hurt(e, 2, m.pos, DamageCause::Lava);
                v.hazardTimer = 0.5f;
            } else if (a.daylight == DaylightReaction::Burn && daylight > 0.5f && v.hazardTimer <= 0.0f &&
                       m.medium != Medium::Water && m.feetMedium != Medium::Water &&
                       openSky(w, ivec3(glm::floor(m.pos + vec3(0.0f, a.height - 0.1f, 0.0f))))) {
                // Sunlight burns: one point a second while under open sky (water or shade saves it).
                hurt(e, 1, m.pos + vec3(0.0f, a.height + 1.0f, 0.0f), DamageCause::Fire);
                v.hazardTimer = 1.0f;
            } else if (v.outOfMedium > 4.0f && v.hazardTimer <= 0.0f) {
                hurt(e, 1, m.pos, DamageCause::Suffocate);
                v.hazardTimer = 1.0f;
            }

            // Hostile attacks.
            v.attackCooldown = std::max(0.0f, v.attackCooldown - dt);
            if (a.temperament == Temperament::Guardian && b.behaviour == Behaviour::Attack && b.prey != net::kInvalidEntity &&
                v.attackCooldown <= 0.0f) {
                auto pit = byId.find(b.prey);
                if (pit != byId.end() && reg.get<Vitals>(pit->second).deadTicks == 0) {
                    const ArchetypeDesc& pa = catalog.get(reg.get<Identity>(pit->second).archetype);
                    const vec3 pp = reg.get<Motion>(pit->second).pos;
                    if (glm::distance(vec2(pp.x, pp.z), vec2(m.pos.x, m.pos.z)) <= a.attackReach + pa.halfWidth + 0.3f) {
                        Hit h;
                        h.amount = a.attackDamage;
                        h.cause = DamageCause::Creature;
                        h.from = m.pos;
                        h.knockback = a.attackKnockback;
                        hitCreature(pit->second, h);
                        v.attackCooldown = a.attackCooldown;
                    }
                }
            }
            if (b.behaviour == Behaviour::Attack && b.target != net::kInvalidPlayer && v.attackCooldown <= 0.0f) {
                for (const Observer& o : players)
                    if (o.player == b.target && glm::distance(o.position, m.pos) <= a.attackReach + 0.3f) {
                        if (env.damagePlayer)
                            env.damagePlayer(o.player, a.attackDamage, DamageCause::Creature);
                        if (env.pushPlayer && a.attackKnockback > 0.0f) {
                            vec3 dir = o.position - m.pos;
                            dir.y = 0.0f;
                            const f32 len = glm::length(dir);
                            dir = len > 1e-4f ? dir / len : vec3(0.0f, 0.0f, 1.0f);
                            env.pushPlayer(o.player, dir * a.attackKnockback + vec3(0.0f, 4.0f, 0.0f));
                        }
                        v.attackCooldown = a.attackCooldown;
                    }
            }
            b.anim = animFor(a, m, b, v);
        }

        // 6. Bodies do not overlap.
        separateBodies(players);

        // Stats.
        stats.alive = static_cast<u32>(reg.storage<Identity>().size());
        stats.perCategory.fill(0);
        for (auto [e, ident] : reg.view<Identity>().each())
            ++stats.perCategory[static_cast<usize>(ident.category)];
    }
};

CreatureSystem::CreatureSystem(CreatureEnv env, const CreatureConfig& config)
    : m_impl(std::make_unique<Impl>(std::move(env), config)) {
    DC_ASSERT(m_impl->env.world);
}
CreatureSystem::~CreatureSystem() = default;

void CreatureSystem::tick(net::Tick tick, f32 dt, std::span<const Observer> players) {
    DC_PROFILE_ZONE();
    m_impl->tickAll(tick, dt, players);
}

void CreatureSystem::appendStates(std::vector<net::EntityState>& out) const {
    const Impl& s = *m_impl;
    for (auto [e, ident, m, b, v] : s.reg.view<const Identity, const Motion, const Brain, const Vitals>().each()) {
        const ArchetypeDesc& a = s.catalog.get(ident.archetype);
        net::EntityState st;
        st.id = ident.id;
        st.kind = a.kind;
        st.position = m.pos;
        st.velocity = m.vel;
        st.yaw = m.yaw;
        st.pitch = m.pitch;
        st.onGround = m.onGround;
        st.archetype = ident.archetype;
        st.variant = ident.variant;
        st.anim = static_cast<u8>(b.anim);
        st.health = v.health;
        st.maxHealth = v.maxHealth;
        out.push_back(st);
    }
}

void CreatureSystem::drainDespawned(std::vector<net::EntityId>& out) {
    out.insert(out.end(), m_impl->despawned.begin(), m_impl->despawned.end());
    m_impl->despawned.clear();
}

net::EntityId CreatureSystem::spawn(ArchetypeId archetype, vec3 position, u8 variant) {
    SpawnCategory cat = SpawnCategory::None;
    if (archetype < m_impl->catalog.size() && !m_impl->catalog.get(archetype).spawns.empty())
        cat = m_impl->catalog.get(archetype).spawns.front().category;
    return m_impl->create(archetype, position, variant, cat);
}

bool CreatureSystem::damage(net::EntityId id, u16 amount, DamageCause cause) {
    auto it = m_impl->byId.find(id);
    if (it == m_impl->byId.end())
        return false;
    return m_impl->hurt(it->second, amount, m_impl->reg.get<Motion>(it->second).pos, cause);
}

bool CreatureSystem::hit(net::EntityId id, const Hit& h) {
    auto it = m_impl->byId.find(id);
    if (it == m_impl->byId.end())
        return false;
    return m_impl->hitCreature(it->second, h);
}

void CreatureSystem::query(vec3 centre, f32 radius, std::vector<Target>& out) const {
    out.clear();
    const Impl& s = *m_impl;
    for (auto [e, ident, m, v] : s.reg.view<const Identity, const Motion, const Vitals>().each()) {
        if (v.deadTicks > 0)
            continue;
        const ArchetypeDesc& a = s.catalog.get(ident.archetype);
        const vec3 lo = m.pos - vec3(a.halfWidth, 0.0f, a.halfWidth);
        const vec3 hi = m.pos + vec3(a.halfWidth, a.height, a.halfWidth);
        const vec3 closest = glm::clamp(centre, lo, hi);
        if (glm::distance(closest, centre) > radius)
            continue;
        out.push_back({ident.id, a.kind, ident.archetype, lo, hi});
    }
}

void CreatureSystem::drainDeaths(std::vector<Death>& out) {
    out.insert(out.end(), m_impl->deaths.begin(), m_impl->deaths.end());
    m_impl->deaths.clear();
}

void CreatureSystem::setSpawnCaps(const std::array<u16, kSpawnCategoryCount>& capPerPlayer) {
    m_impl->config.capPerPlayer = capPerPlayer;
}
const std::array<u16, kSpawnCategoryCount>& CreatureSystem::spawnCaps() const {
    return m_impl->config.capPerPlayer;
}

void CreatureSystem::despawn(net::EntityId id) {
    auto it = m_impl->byId.find(id);
    if (it != m_impl->byId.end())
        m_impl->destroy(it->second);
}

void CreatureSystem::clear() {
    std::vector<entt::entity> all;
    for (auto [e, ident] : m_impl->reg.view<Identity>().each())
        all.push_back(e);
    for (entt::entity e : all)
        m_impl->destroy(e);
    m_impl->pathQueue.clear();
}

std::optional<CreatureInfo> CreatureSystem::info(net::EntityId id) const {
    const Impl& s = *m_impl;
    auto it = s.byId.find(id);
    if (it == s.byId.end())
        return std::nullopt;
    const entt::entity e = it->second;
    CreatureInfo info;
    const Identity& ident = s.reg.get<Identity>(e);
    const Motion& m = s.reg.get<Motion>(e);
    const Brain& b = s.reg.get<Brain>(e);
    const Vitals& v = s.reg.get<Vitals>(e);
    info.state.id = ident.id;
    info.state.kind = s.catalog.get(ident.archetype).kind;
    info.state.position = m.pos;
    info.state.velocity = m.vel;
    info.state.yaw = m.yaw;
    info.state.archetype = ident.archetype;
    info.state.variant = ident.variant;
    info.state.anim = static_cast<u8>(b.anim);
    info.state.health = v.health;
    info.state.maxHealth = v.maxHealth;
    info.behaviour = b.behaviour;
    info.category = ident.category;
    info.goal = b.goal;
    info.hasPath = !s.reg.get<Nav>(e).path.empty();
    if (const Home* home = s.reg.try_get<Home>(e)) {
        info.hasHome = true;
        info.home = home->pos;
        info.settlement = home->settlement;
    }
    return info;
}

usize CreatureSystem::count() const { return m_impl->reg.storage<Identity>().size(); }
const CreatureStats& CreatureSystem::stats() const { return m_impl->stats; }
const Catalog& CreatureSystem::catalog() const { return m_impl->catalog; }
const MediumTable& CreatureSystem::media() const { return m_impl->media; }

} // namespace dc::creatures
