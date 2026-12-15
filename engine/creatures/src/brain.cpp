// Utility AI. On each think, every behaviour the archetype allows (weight > 0)
// gets a score from the situation (threats, medium, home, neighbours), times
// its archetype weight, plus a little noise so a herd does not act in
// lockstep. The current behaviour gets a bonus until its timer runs out, which
// stops dithering between two near-equal choices. Choosing a behaviour sets
// the creature's goal; walkers then queue a path search.

#include <algorithm>
#include <cmath>
#include <limits>

#include "internal.hpp"

namespace dc::creatures::detail {
namespace {

constexpr f32 kInertia = 0.25f;

bool isHusbandry(Behaviour b) {
    return b == Behaviour::Follow || b == Behaviour::Mate || b == Behaviour::Sit || b == Behaviour::Guard;
}
// Husbandry behaviours need no archetype weight: the cues decide.
f32 weightOf(const ArchetypeDesc& a, Behaviour b) {
    return isHusbandry(b) ? 1.0f : a.behaviours[static_cast<usize>(b)];
}
// Behaviours that chase a moving point: re-aimed every think, re-pathed only when it moved.
bool chases(Behaviour b) {
    return b == Behaviour::Hunt || b == Behaviour::Follow || b == Behaviour::Mate || b == Behaviour::Guard;
}

const Observer* nearestPlayer(std::span<const Observer> players, vec3 pos, f32& dist) {
    const Observer* best = nullptr;
    dist = std::numeric_limits<f32>::max();
    for (const Observer& o : players) {
        if (!o.targetable)
            continue; // creative and spectator players: not prey, not a threat
        const f32 d = glm::distance(o.position, pos);
        if (d < dist) {
            dist = d;
            best = &o;
        }
    }
    return best;
}

bool wrongMedium(const ThinkContext& c, const Motion& m) {
    const ArchetypeDesc& a = c.a;
    if (m.medium == Medium::Lava && !a.fireproof)
        return true;
    if (a.locomotion == Locomotion::Swimmer)
        return m.medium != homeMedium(a);
    if (a.locomotion == Locomotion::Flier)
        return m.medium != Medium::Air;
    return m.medium == Medium::Water && !a.canSwim;
}

// A random standable cell near `centre`, or nullopt after a few tries.
std::optional<vec3> walkGoal(const ThinkContext& c, Brain& b, vec3 centre, f32 radius) {
    const WalkerShape shape = shapeOf(c.a);
    for (int attempt = 0; attempt < 8; ++attempt) {
        const f32 ang = b.rng.range(0.0f, 6.2831853f);
        const f32 r = radius * std::sqrt(b.rng.uniform());
        const ivec3 col(glm::floor(centre + vec3(std::cos(ang) * r, 0.0f, std::sin(ang) * r)));
        for (i32 dy = 4; dy >= -6; --dy) {
            const ivec3 cell = col + ivec3(0, dy, 0);
            if (c.w.walkable(cell, shape) && (c.a.canSwim || c.w.at(cell) != Medium::Water))
                return vec3(cell) + vec3(0.5f, 0.0f, 0.5f);
        }
    }
    return std::nullopt;
}

// A random point in the creature's own medium near `centre`.
std::optional<vec3> mediumGoal(const ThinkContext& c, Brain& b, vec3 centre, f32 radius, Medium med) {
    for (int attempt = 0; attempt < 8; ++attempt) {
        const vec3 off(b.rng.range(-radius, radius), b.rng.range(-radius * 0.35f, radius * 0.35f),
                       b.rng.range(-radius, radius));
        const vec3 p = centre + off;
        if (c.w.at(p) == med && c.w.at(p + vec3(0.0f, c.a.height, 0.0f)) == med)
            return glm::floor(p) + vec3(0.5f, 0.1f, 0.5f);
    }
    return std::nullopt;
}

// Nearest cell of the medium the creature should be in, searching outward.
std::optional<vec3> escapeGoal(const ThinkContext& c, const Motion& m) {
    const ArchetypeDesc& a = c.a;
    const ivec3 origin(glm::floor(m.pos));
    const WalkerShape shape = shapeOf(a);
    const Medium want = homeMedium(a);
    for (i32 r = 1; r <= 8; ++r)
        for (i32 dz = -r; dz <= r; ++dz)
            for (i32 dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != r)
                    continue;
                for (i32 dy = 2; dy >= -3; --dy) {
                    const ivec3 cell = origin + ivec3(dx, dy, dz);
                    if (isSwimmerLike(a)) {
                        if (c.w.at(cell) == want)
                            return vec3(cell) + vec3(0.5f);
                    } else if (c.w.walkable(cell, shape) && c.w.at(cell) == Medium::Air &&
                               c.w.at(cell - ivec3(0, 1, 0)) == Medium::Solid) {
                        return vec3(cell) + vec3(0.5f, 0.0f, 0.5f);
                    }
                }
            }
    return std::nullopt;
}

// A ceiling voxel above open air for a bat to hang from.
std::optional<vec3> roostGoal(const ThinkContext& c, const Motion& m) {
    const ivec3 origin(glm::floor(m.pos));
    for (i32 dy = 1; dy <= 8; ++dy) {
        const ivec3 cell = origin + ivec3(0, dy, 0);
        if (c.w.at(cell) == Medium::Solid) {
            const f32 top = static_cast<f32>(cell.y) - c.a.height - 0.01f;
            return vec3(m.pos.x, top, m.pos.z);
        }
        if (c.w.at(cell) != Medium::Air)
            return std::nullopt;
    }
    return std::nullopt;
}

} // namespace

f32 scoreOf(const ThinkContext& c, const Motion& m, const Brain& b, const Vitals& v, Behaviour beh) {
    const ArchetypeDesc& a = c.a;
    const f32 w = weightOf(a, beh);
    if (w <= 0.0f)
        return 0.0f;
    f32 dist = 0.0f;
    const Observer* p = nearestPlayer(c.players, m.pos, dist);
    const bool swimmerLike = isSwimmerLike(a);
    f32 s = 0.0f;
    switch (beh) {
    case Behaviour::Idle: s = 0.3f; break;
    case Behaviour::Wander: s = 0.45f; break;
    case Behaviour::Graze: s = (!swimmerLike && m.onGround) ? 0.35f : 0.0f; break;
    case Behaviour::Flee:
        // Passive animals are calm around players: they keep wandering and
        // grazing however close someone walks. Only being hurt makes them bolt
        // (for the panic seconds after the hit). Hiding animals (hedgehogs,
        // pufferfish) still curl up when someone is right next to them, since
        // that keeps them in place.
        if (v.panic > 0.0f)
            s = 1.6f;
        break;
    case Behaviour::Hide:
        if (v.panic > 0.0f || (a.temperament == Temperament::Skittish && p && dist < a.fearRadius))
            s = 1.7f;
        break;
    case Behaviour::Roost: s = 0.35f; break;
    case Behaviour::Visit: s = c.settlement && !c.settlement->data.pois.empty() ? 0.5f : 0.0f; break;
    case Behaviour::Socialize: {
        if (p && dist < 6.0f)
            s = 0.9f;
        else
            for (const Neighbour& n : c.neighbours)
                if (glm::distance(n.position, m.pos) < 10.0f) {
                    s = 0.35f;
                    break;
                }
        break;
    }
    case Behaviour::GoHome:
        if (c.home && glm::distance(vec2(c.home->pos.x, c.home->pos.z), vec2(m.pos.x, m.pos.z)) > c.home->radius)
            s = 2.0f;
        break;
    case Behaviour::Hunt:
        if (a.temperament == Temperament::Guardian) {
            if (c.prey != net::kInvalidEntity)
                s = 1.5f + (1.0f - std::min(1.0f, glm::distance(c.preyPos, m.pos) / a.senseRadius));
        } else if (a.temperament == Temperament::Hostile && p && dist < a.senseRadius)
            s = 1.0f + (1.0f - dist / a.senseRadius);
        else if (a.temperament == Temperament::Hostile && p && v.panic > 0.0f && dist < a.senseRadius * 3.0f)
            s = 1.2f; // shot from afar: come after the shooter
        break;
        break;
    case Behaviour::Attack:
        if (a.temperament == Temperament::Guardian) {
            if (c.prey != net::kInvalidEntity &&
                glm::distance(vec2(c.preyPos.x, c.preyPos.z), vec2(m.pos.x, m.pos.z)) < a.attackReach)
                s = 3.0f;
        } else if (a.temperament == Temperament::Hostile && p && dist < a.attackReach)
            s = 3.0f;
        break;
    case Behaviour::Escape: s = wrongMedium(c, m) ? 3.0f : 0.0f; break;
    case Behaviour::Follow:
        if (c.cues && c.cues->hasFollow && glm::distance(c.cues->follow, m.pos) > c.cues->followNear)
            s = c.cues->followScore;
        break;
    case Behaviour::Mate: s = c.cues && c.cues->hasMate ? 1.9f : 0.0f; break;
    case Behaviour::Sit: s = c.cues && c.cues->sitting ? 2.5f : 0.0f; break;
    case Behaviour::Guard: s = c.cues && c.cues->hasGuard ? 2.2f : 0.0f; break;
    case Behaviour::Sleep:
        // Villagers go to bed at night (and stay there until morning).
        if (a.temperament == Temperament::Villager && c.home && c.daylight < kBedtimeDaylight)
            s = 2.8f;
        break;
    case Behaviour::Work:
        // Shopkeepers mind their shop by day (and go home to bed at night).
        if (a.temperament == Temperament::Villager && c.home && c.home->hasWork && c.daylight >= kWorkDaylight)
            s = 2.4f;
        break;
    case Behaviour::Count: break;
    }
    if (s <= 0.0f)
        return 0.0f;
    s *= w;
    if (beh == b.behaviour && b.behaviourTime > 0.0f)
        s += kInertia;
    return s;
}

bool think(const ThinkContext& c, Motion& m, Brain& b, Vitals& v) {
    const ArchetypeDesc& a = c.a;
    Behaviour best = Behaviour::Idle;
    f32 bestScore = -1.0f;
    for (usize i = 0; i < static_cast<usize>(Behaviour::Count); ++i) {
        const auto beh = static_cast<Behaviour>(i);
        const f32 s = scoreOf(c, m, b, v, beh);
        if (s <= 0.0f)
            continue;
        const f32 noisy = s + b.rng.uniform() * 0.2f;
        if (noisy > bestScore) {
            bestScore = noisy;
            best = beh;
        }
    }

    // Keep going with a behaviour that still has a goal or time left, unless something better appeared.
    const bool keep = best == b.behaviour && (b.behaviourTime > 0.0f || b.hasGoal);
    const bool urgent = best == Behaviour::Flee || best == Behaviour::Attack || best == Behaviour::Escape ||
                        chases(best);
    if (keep && !urgent)
        return false;

    f32 dist = 0.0f;
    const Observer* p = nearestPlayer(c.players, m.pos, dist);
    const bool swimmerLike = isSwimmerLike(a);
    const Medium med = homeMedium(a);
    const vec3 anchor = c.home ? c.home->pos : m.pos;
    const vec3 oldGoal = b.goal;
    const bool hadGoal = b.hasGoal;
    const Behaviour previous = b.behaviour;

    b.behaviour = best;
    b.running = false;
    b.hasLookAt = false;
    b.target = net::kInvalidPlayer;
    b.prey = net::kInvalidEntity;
    const bool guarding = a.temperament == Temperament::Guardian && c.prey != net::kInvalidEntity;
    std::optional<vec3> goal;
    switch (best) {
    case Behaviour::Idle:
    case Behaviour::Graze:
    case Behaviour::Hide:
        b.behaviourTime = b.rng.range(2.0f, 6.0f);
        if (best == Behaviour::Hide)
            b.behaviourTime = 1.0f;
        if (p && best == Behaviour::Idle && dist < 8.0f) {
            b.lookAt = p->position;
            b.hasLookAt = true;
        }
        break;
    case Behaviour::Wander:
        b.behaviourTime = 0.0f;
        if (a.schools && !c.neighbours.empty()) {
            // A school wanders as one: every member picks its goal near the
            // school's centre, so individual goals never pull it apart.
            vec3 school = m.pos;
            for (const Neighbour& n : c.neighbours)
                school += n.position;
            school /= static_cast<f32>(c.neighbours.size() + 1);
            const f32 r = std::min(a.wanderRadius, 2.5f);
            goal = swimmerLike ? mediumGoal(c, b, school, r, med) : walkGoal(c, b, school, r);
        } else {
            goal = swimmerLike ? mediumGoal(c, b, anchor, a.wanderRadius, med) : walkGoal(c, b, anchor, a.wanderRadius);
        }
        break;
    case Behaviour::Flee: {
        b.running = true;
        b.behaviourTime = 1.0f;
        const vec3 from = v.panic > 0.0f ? v.panicFrom : (p ? p->position : m.pos);
        vec3 away = m.pos - from;
        away.y = 0.0f;
        if (glm::length(away) < 1e-3f)
            away = forwardOf(b.rng.range(-3.14f, 3.14f));
        away = glm::normalize(away);
        const vec3 centre = m.pos + away * (a.fearRadius + 4.0f);
        goal = swimmerLike ? mediumGoal(c, b, centre + vec3(0.0f, (m.pos - from).y > 0 ? 1.0f : -1.0f, 0.0f), 3.0f, med)
                           : walkGoal(c, b, centre, 3.0f);
        break;
    }
    case Behaviour::Roost:
        b.behaviourTime = b.rng.range(6.0f, 14.0f);
        goal = roostGoal(c, m);
        if (!goal)
            b.behaviour = Behaviour::Idle;
        break;
    case Behaviour::Visit: {
        b.behaviourTime = b.rng.range(4.0f, 9.0f); // linger once there
        const auto& pois = c.settlement->data.pois;
        const SettlementPoi& poi = pois[static_cast<usize>(b.rng.rangeInt(0, static_cast<i32>(pois.size()) - 1))];
        goal = walkGoal(c, b, vec3(poi.pos) + vec3(0.5f, 0.0f, 0.5f), 2.0f);
        break;
    }
    case Behaviour::Socialize: {
        b.behaviourTime = b.rng.range(3.0f, 6.0f);
        vec3 who = p && dist < 6.0f ? p->position : m.pos;
        if (!(p && dist < 6.0f))
            for (const Neighbour& n : c.neighbours)
                if (glm::distance(n.position, m.pos) < 10.0f) {
                    who = n.position;
                    break;
                }
        b.lookAt = who;
        b.hasLookAt = true;
        const vec3 toward = m.pos - who;
        if (glm::length(toward) > 2.5f)
            goal = walkGoal(c, b, who + glm::normalize(toward) * 1.6f, 1.0f);
        break;
    }
    case Behaviour::GoHome:
        b.behaviourTime = 0.0f;
        goal = walkGoal(c, b, c.home->pos, 2.0f);
        break;
    case Behaviour::Hunt:
        b.running = true;
        b.behaviourTime = 0.5f;
        if (guarding) {
            b.prey = c.prey;
            b.lookAt = c.preyPos;
            b.hasLookAt = true;
            goal = vec3(glm::floor(c.preyPos)) + vec3(0.5f, 0.0f, 0.5f);
            break;
        }
        b.target = p->player;
        b.lookAt = p->position;
        b.hasLookAt = true;
        goal = vec3(glm::floor(p->position)) + vec3(0.5f, 0.0f, 0.5f);
        break;
    case Behaviour::Attack:
        b.behaviourTime = 0.5f;
        if (guarding) {
            b.prey = c.prey;
            b.lookAt = c.preyPos;
            b.hasLookAt = true;
            break;
        }
        b.target = p->player;
        b.lookAt = p->position;
        b.hasLookAt = true;
        break;
    case Behaviour::Escape:
        b.running = true;
        b.behaviourTime = 1.0f;
        goal = escapeGoal(c, m);
        break;
    case Behaviour::Follow:
    case Behaviour::Mate:
    case Behaviour::Guard: {
        const vec3 to = best == Behaviour::Follow ? c.cues->follow
                        : best == Behaviour::Mate ? c.cues->mate
                                                  : c.cues->guard;
        b.behaviourTime = 0.5f;
        b.running = best == Behaviour::Guard || (best == Behaviour::Follow && glm::distance(to, m.pos) > 10.0f);
        b.lookAt = to;
        b.hasLookAt = true;
        goal = swimmerLike ? to : vec3(glm::floor(to + vec3(0.0f, 0.01f, 0.0f))) + vec3(0.5f, 0.0f, 0.5f);
        break;
    }
    case Behaviour::Sit:
        b.behaviourTime = 1.0f;
        break;
    case Behaviour::Sleep: {
        // The bed nearest the villager's front door, else the doorstep.
        b.behaviourTime = 10.0f;
        vec3 bed = c.home->pos;
        f32 bestBed = 12.0f;
        if (c.settlement)
            for (const SettlementPoi& poi : c.settlement->data.pois) {
                const vec3 at = vec3(poi.pos) + vec3(0.5f, 0.0f, 0.5f);
                const f32 d = glm::distance(at, c.home->pos);
                if (poi.kind == PoiKind::Bed && d < bestBed) {
                    bestBed = d;
                    bed = at;
                }
            }
        if (glm::distance(vec2(bed.x, bed.z), vec2(m.pos.x, m.pos.z)) < 0.9f && std::abs(bed.y - m.pos.y) < 1.5f)
            break; // in bed: lie still
        const ivec3 cell(glm::floor(bed + vec3(0.0f, 0.01f, 0.0f)));
        if (c.w.walkable(cell, shapeOf(a)))
            goal = vec3(cell) + vec3(0.5f, 0.0f, 0.5f);
        else
            goal = walkGoal(c, b, bed, 1.5f);
        break;
    }
    case Behaviour::Work: {
        // Behind the counter, facing the customer's side (or a player at it).
        b.behaviourTime = 6.0f;
        const vec3 spot = c.home->work;
        if (glm::distance(vec2(spot.x, spot.z), vec2(m.pos.x, m.pos.z)) < 0.6f && std::abs(spot.y - m.pos.y) < 1.5f) {
            b.lookAt = p && dist < 6.0f ? p->position : c.home->counter + vec3(0.0f, 1.5f, 0.0f);
            b.hasLookAt = true;
            break;
        }
        const ivec3 cell(glm::floor(spot + vec3(0.0f, 0.01f, 0.0f)));
        if (c.w.walkable(cell, shapeOf(a)))
            goal = vec3(cell) + vec3(0.5f, 0.0f, 0.5f);
        else
            goal = walkGoal(c, b, spot, 1.5f);
        break;
    }
    case Behaviour::Count:
        break;
    }
    b.hasGoal = goal.has_value();
    if (goal)
        b.goal = *goal;
    // Chasing re-targets every think; only ask for a new path when the target moved.
    if (chases(best) && hadGoal && previous == best && glm::distance(oldGoal, b.goal) < 2.0f) {
        b.goal = oldGoal;
        return false;
    }
    return b.hasGoal;
}

} // namespace dc::creatures::detail
