#include "boss_sim.hpp"

#include <algorithm>
#include <cmath>
#include <format>

#include "dc/core/hash.hpp"
#include "dc/core/profile.hpp"

namespace dc::sim {

namespace {

constexpr f32 kPlayerHalfWidth = 0.3f;
constexpr f32 kPlayerHeight = 1.8f;
constexpr f32 kFireballRadius = 0.35f;
constexpr f32 kCorridorReach = 14.0f; // metres past the hall's edge that still count as the fight

} // namespace

std::string encodeBossState(bool defeated) { return std::format("dcboss 1\ndefeated {}\n", defeated ? 1 : 0); }

std::optional<bool> decodeBossState(std::string_view text) {
    if (!text.starts_with("dcboss 1\n"))
        return std::nullopt;
    const usize at = text.find("defeated ");
    if (at == std::string_view::npos || at + 9 >= text.size())
        return std::nullopt;
    const char c = text[at + 9];
    if (c != '0' && c != '1')
        return std::nullopt;
    return c == '1';
}

BossSim::BossSim(const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks, u64 seed)
    : m_config(config), m_creatures(creatures), m_hooks(std::move(hooks)), m_rng(mix64(seed ^ 0xB055B055ull)) {
    if (std::optional<creatures::ArchetypeId> a = creatures.catalog().find(config.boss.creature))
        m_archetype = *a;
    if (std::optional<creatures::ArchetypeId> a = creatures.catalog().find(config.boss.minion))
        m_minion = *a;
    if (config.content)
        m_fireballItem = config.content->items.find(config.boss.fireballItem).value_or(items::kNoItem);
}

f32 BossSim::rand01() {
    m_rng = mix64(m_rng + 0x9E3779B97F4A7C15ull);
    return static_cast<f32>(m_rng >> 40) * (1.0f / 16777216.0f);
}

bool BossSim::inArena(const PlayerInfo& p, f32 radius) const {
    const BossLair& l = *m_config.bossLair;
    const vec3 c = vec3(l.centre) + vec3(0.5f, 1.0f, 0.5f);
    const vec3 d = p.move.position - c;
    return d.x * d.x + d.z * d.z <= radius * radius && d.y >= -4.0f && d.y <= l.height;
}

void BossSim::wake() {
    const BossLair& l = *m_config.bossLair;
    m_boss = m_creatures.spawn(m_archetype, vec3(l.centre) + vec3(0.5f, 1.0f, 0.5f));
    if (m_boss == net::kInvalidEntity)
        return;
    const BossParams& b = m_config.boss;
    m_volley = 2.0f;
    m_summon = b.summonSeconds * 0.5f;
    m_slam = b.slamSeconds;
    m_empty = 0.0f;
    m_enraged = false;
    if (std::optional<creatures::CreatureInfo> info = m_creatures.info(m_boss)) {
        m_health = info->state.health;
        m_maxHealth = info->state.maxHealth;
    }
    if (m_hooks.announce)
        m_hooks.announce("The Hollow King wakes.");
}

void BossSim::sleep() {
    if (m_boss != net::kInvalidEntity)
        m_creatures.despawn(m_boss);
    for (net::EntityId id : m_minions)
        m_creatures.despawn(id);
    m_minions.clear();
    m_boss = net::kInvalidEntity;
    m_enraged = false;
}

void BossSim::volley(vec3 from, const PlayerInfo& target) {
    const BossParams& b = m_config.boss;
    const vec3 aim = target.move.position + vec3(0.0f, 1.0f, 0.0f) - from;
    const f32 len = glm::length(aim);
    if (len < 0.01f)
        return;
    const vec3 dir = aim / len;
    const f32 yaw = std::atan2(dir.x, dir.z);
    const f32 flat = std::sqrt(dir.x * dir.x + dir.z * dir.z);
    const u32 n = std::max<u32>(1, b.volleySize);
    for (u32 i = 0; i < n; ++i) {
        const f32 off = (static_cast<f32>(i) - static_cast<f32>(n - 1) * 0.5f) * b.volleySpread;
        const vec3 v(std::sin(yaw + off) * flat, dir.y, std::cos(yaw + off) * flat);
        Fireball f;
        f.id = m_hooks.allocateId ? m_hooks.allocateId() : net::kInvalidEntity;
        f.position = from;
        f.velocity = v * b.fireballSpeed;
        m_fireballs.push_back(f);
    }
}

void BossSim::summon(vec3 at) {
    if (m_minion == creatures::kNoArchetype)
        return;
    const BossParams& b = m_config.boss;
    const u32 room = b.maxMinions > m_minions.size() ? b.maxMinions - static_cast<u32>(m_minions.size()) : 0u;
    const u32 n = std::min(room, b.summonCount);
    for (u32 i = 0; i < n; ++i) {
        // On free floor in a ring around the boss; its own spot if none is free.
        vec3 spot = at;
        for (u32 tries = 0; tries < 6; ++tries) {
            const f32 a = rand01() * 6.2831853f;
            const vec3 p = at + vec3(std::cos(a), 0.0f, std::sin(a)) * (3.0f + rand01() * 2.0f);
            const ivec3 v(static_cast<i32>(std::floor(p.x)), static_cast<i32>(std::floor(p.y)),
                          static_cast<i32>(std::floor(p.z)));
            if (m_hooks.solid && !m_hooks.solid(v) && !m_hooks.solid(v + ivec3(0, 1, 0)) &&
                m_hooks.solid(v - ivec3(0, 1, 0))) {
                spot = vec3(v) + vec3(0.5f, 0.0f, 0.5f);
                break;
            }
        }
        const net::EntityId id = m_creatures.spawn(m_minion, spot);
        if (id != net::kInvalidEntity)
            m_minions.push_back(id);
    }
}

void BossSim::slam(vec3 at, std::span<PlayerInfo> players) {
    const BossParams& b = m_config.boss;
    for (PlayerInfo& p : players) {
        vec3 d = p.move.position - at;
        d.y = 0.0f;
        const f32 dist = glm::length(d);
        if (dist > b.slamRadius || std::abs(p.move.position.y - at.y) > 2.5f)
            continue;
        const vec3 out = dist > 0.01f ? d / dist : vec3(1.0f, 0.0f, 0.0f);
        if (m_hooks.damagePlayer)
            m_hooks.damagePlayer(p, b.slamDamage, creatures::DamageCause::Creature);
        if (m_hooks.push)
            m_hooks.push(p, out * b.slamPush + vec3(0.0f, b.slamPush * 0.6f, 0.0f));
    }
}

void BossSim::stepFireballs(std::span<PlayerInfo> players, f32 dt) {
    const BossParams& b = m_config.boss;
    for (usize i = 0; i < m_fireballs.size();) {
        Fireball& f = m_fireballs[i];
        bool gone = false;
        // Sub-steps of at most half a metre so it never skips through a wall or a player.
        const f32 dist = glm::length(f.velocity) * dt;
        const u32 steps = std::max(1u, static_cast<u32>(std::ceil(dist / 0.5f)));
        const vec3 step = f.velocity * (dt / static_cast<f32>(steps));
        for (u32 s = 0; s < steps && !gone; ++s) {
            f.position += step;
            f.travelled += glm::length(step);
            for (PlayerInfo& p : players) {
                const vec3 lo = p.move.position - vec3(kPlayerHalfWidth + kFireballRadius, kFireballRadius,
                                                       kPlayerHalfWidth + kFireballRadius);
                const vec3 hi = p.move.position + vec3(kPlayerHalfWidth + kFireballRadius,
                                                       kPlayerHeight + kFireballRadius,
                                                       kPlayerHalfWidth + kFireballRadius);
                if (glm::all(glm::greaterThanEqual(f.position, lo)) && glm::all(glm::lessThanEqual(f.position, hi))) {
                    // A raised shield facing the fireball stops it (and its knockback).
                    const vec3 from = f.position - glm::normalize(f.velocity) * 2.0f;
                    if (m_hooks.shieldStops && m_hooks.shieldStops(p, from, b.fireballDamage)) {
                        gone = true;
                        break;
                    }
                    if (m_hooks.damagePlayer)
                        m_hooks.damagePlayer(p, b.fireballDamage, creatures::DamageCause::Fire);
                    if (m_hooks.push)
                        m_hooks.push(p, glm::normalize(f.velocity) * 4.0f + vec3(0.0f, 3.0f, 0.0f));
                    gone = true;
                    break;
                }
            }
            const ivec3 v(static_cast<i32>(std::floor(f.position.x)), static_cast<i32>(std::floor(f.position.y)),
                          static_cast<i32>(std::floor(f.position.z)));
            if (!gone && ((m_hooks.solid && m_hooks.solid(v)) || f.travelled > b.fireballRange))
                gone = true; // bursts on the wall; blocks are never broken
        }
        if (gone) {
            m_despawned.push_back(f.id);
            m_fireballs[i] = m_fireballs.back();
            m_fireballs.pop_back();
        } else {
            ++i;
        }
    }
}

void BossSim::tick(std::span<PlayerInfo> players, std::span<const creatures::Death> deaths, f32 dt) {
    DC_PROFILE_ZONE();
    stepFireballs(players, dt);
    if (!configured())
        return;
    const BossParams& b = m_config.boss;
    const BossLair& l = *m_config.bossLair;

    // Minions that died or went away.
    std::erase_if(m_minions, [&](net::EntityId id) { return !m_creatures.info(id).has_value(); });

    // The boss: killed by a player (defeat), or gone some other way (it comes back).
    if (m_boss != net::kInvalidEntity) {
        for (const creatures::Death& d : deaths)
            if (d.id == m_boss) {
                m_boss = net::kInvalidEntity;
                if (d.killer != net::kInvalidPlayer) {
                    m_defeated = true;
                    std::string who = "Someone";
                    for (const PlayerInfo& p : players)
                        if (p.id == d.killer)
                            who = p.name;
                    for (net::EntityId id : m_minions)
                        m_creatures.despawn(id);
                    m_minions.clear();
                    if (m_hooks.announce)
                        m_hooks.announce(std::format("{} has defeated the Hollow King!", who));
                }
                break;
            }
        if (m_boss != net::kInvalidEntity && !m_creatures.info(m_boss))
            m_boss = net::kInvalidEntity; // despawned (Peaceful, nobody near)
    }
    if (m_defeated)
        return;
    const bool peaceful = m_config.difficulty == world::Difficulty::Peaceful;

    if (m_boss == net::kInvalidEntity) {
        if (peaceful)
            return;
        for (const PlayerInfo& p : players)
            if (inArena(p, std::min(b.wakeRadius, l.radius))) {
                wake();
                break;
            }
        return;
    }

    const std::optional<creatures::CreatureInfo> info = m_creatures.info(m_boss);
    if (!info)
        return;
    m_health = info->state.health;
    m_maxHealth = info->state.maxHealth;
    const vec3 at = info->state.position;

    // Nobody in the arena for a while: back to sleep, healed.
    const PlayerInfo* target = nullptr;
    f32 best = 1e30f;
    // The gate corridors (12 m past the wall) and the first metres of a dug
    // tunnel count as the fight: standing there used to stop every attack and
    // let him reset to full health after 30 s (playtest 2026-12-15).
    for (const PlayerInfo& p : players) {
        if (!inArena(p, l.radius + kCorridorReach))
            continue;
        const vec3 d = p.move.position - at;
        const f32 d2 = glm::dot(d, d);
        if (d2 < best) {
            best = d2;
            target = &p;
        }
    }
    if (!target) {
        m_empty += dt;
        if (m_empty >= b.resetSeconds)
            sleep();
        return;
    }
    m_empty = 0.0f;

    if (!m_enraged && m_maxHealth > 0 && static_cast<f32>(m_health) <= static_cast<f32>(m_maxHealth) * b.enrageAt) {
        m_enraged = true;
        m_summon = 1.0f;
        if (m_hooks.announce)
            m_hooks.announce("The Hollow King is enraged!");
    }

    const f32 height = m_creatures.catalog().get(m_archetype).height;
    m_volley -= dt;
    if (m_volley <= 0.0f) {
        volley(at + vec3(0.0f, height * 0.75f, 0.0f), *target);
        m_volley = m_enraged ? b.enragedVolleySeconds : b.volleySeconds;
    }
    if (!m_enraged)
        return;
    m_summon -= dt;
    if (m_summon <= 0.0f) {
        summon(at);
        m_summon = b.summonSeconds;
    }
    m_slam -= dt;
    if (m_slam <= 0.0f) {
        if (std::sqrt(best) <= b.slamRadius) {
            slam(at, players);
            m_slam = b.slamSeconds;
        } else {
            m_slam = 0.5f; // ready: slams as soon as someone comes close
        }
    }
}

void BossSim::appendStates(std::vector<net::EntityState>& out) const {
    for (const Fireball& f : m_fireballs) {
        net::EntityState e;
        e.id = f.id;
        e.kind = net::EntityKind::Projectile;
        e.position = f.position;
        e.velocity = f.velocity;
        e.yaw = std::atan2(-f.velocity.x, -f.velocity.z);
        e.pitch = std::atan2(f.velocity.y, std::sqrt(f.velocity.x * f.velocity.x + f.velocity.z * f.velocity.z));
        e.item = m_fireballItem;
        e.count = 1;
        out.push_back(e);
    }
}

void BossSim::appendProjectiles(std::vector<Sim::Projectile>& out) const {
    for (const Fireball& f : m_fireballs) {
        Sim::Projectile p;
        p.entity = f.id;
        p.position = f.position;
        p.velocity = f.velocity;
        p.item = m_fireballItem;
        p.damage = m_config.boss.fireballDamage;
        out.push_back(p);
    }
}

void BossSim::drainDespawned(std::vector<net::EntityId>& out) {
    out.insert(out.end(), m_despawned.begin(), m_despawned.end());
    m_despawned.clear();
}

BossStatus BossSim::status() const {
    BossStatus s;
    s.configured = configured();
    s.defeated = m_defeated;
    s.awake = m_boss != net::kInvalidEntity;
    s.enraged = m_enraged;
    s.entity = m_boss;
    s.health = s.awake ? m_health : 0;
    s.maxHealth = m_maxHealth;
    s.minions = static_cast<u32>(m_minions.size());
    s.fireballs = static_cast<u32>(m_fireballs.size());
    return s;
}

} // namespace dc::sim
