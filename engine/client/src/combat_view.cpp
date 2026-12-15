#include "combat_view.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

#include "dc/core/hash.hpp"
#include "dc/creatures/catalog.hpp"

namespace dc::client {
namespace {

constexpr f32 kNumberSeconds = 0.9f;
constexpr f32 kNumberRise = 0.9f;     // metres over its life
constexpr f32 kGlyph = 0.15f;         // metres per glyph
constexpr f32 kHurtFade = 1.6f;       // hurt flash fades over ~0.6 s
constexpr f32 kPlayerHeight = 1.8f;

f32 heightOf(const net::EntityState& e) {
    if (e.kind == net::EntityKind::Player)
        return kPlayerHeight;
    const creatures::Catalog& c = creatures::defaultCatalog();
    if (e.archetype != creatures::kNoArchetype && e.archetype < c.size())
        return c.get(e.archetype).height;
    return 1.0f;
}

bool targetable(net::EntityKind k) {
    return k == net::EntityKind::Monster || k == net::EntityKind::Creature || k == net::EntityKind::Npc;
}

f32 rayBox(vec3 o, vec3 d, vec3 lo, vec3 hi) {
    f32 tmin = 0.0f, tmax = std::numeric_limits<f32>::max();
    for (int i = 0; i < 3; ++i) {
        if (std::abs(d[i]) < 1e-8f) {
            if (o[i] < lo[i] || o[i] > hi[i])
                return -1.0f;
            continue;
        }
        f32 t1 = (lo[i] - o[i]) / d[i], t2 = (hi[i] - o[i]) / d[i];
        if (t1 > t2)
            std::swap(t1, t2);
        tmin = std::max(tmin, t1);
        tmax = std::min(tmax, t2);
        if (tmin > tmax)
            return -1.0f;
    }
    return tmin;
}

} // namespace

std::optional<EntityPick> pickEntity(std::span<const creatures::SmoothedEntity> entities, vec3 origin, vec3 dir,
                                     f32 maxDistance) {
    const creatures::Catalog& catalog = creatures::defaultCatalog();
    std::optional<EntityPick> best;
    for (const creatures::SmoothedEntity& s : entities) {
        const net::EntityState& e = s.state;
        if (!targetable(e.kind) || e.health == 0 || e.archetype == creatures::kNoArchetype ||
            e.archetype >= catalog.size())
            continue;
        const creatures::ArchetypeDesc& a = catalog.get(e.archetype);
        const vec3 slack(0.1f); // a touch fatter than the body, like the server's melee boxes
        const vec3 lo = e.position - vec3(a.halfWidth, 0.0f, a.halfWidth) - slack;
        const vec3 hi = e.position + vec3(a.halfWidth, a.height, a.halfWidth) + slack;
        const f32 t = rayBox(origin, dir, lo, hi);
        if (t < 0.0f || t > maxDistance || (best && t >= best->distance))
            continue;
        best = EntityPick{e.id, t, e.kind, e.archetype, e.health, e.maxHealth};
    }
    return best;
}

void CombatView::setLocalPlayers(std::span<const net::PlayerId> ids) {
    m_local.resize(ids.size());
    for (usize i = 0; i < ids.size(); ++i)
        m_local[i].id = ids[i];
}

void CombatView::observe(const net::ServerUpdate& u) {
    for (const net::EntityState& e : u.entities) {
        if (e.kind == net::EntityKind::Item || e.kind == net::EntityKind::Projectile || e.kind == net::EntityKind::XpOrb)
            continue;
        Local* local = nullptr;
        if (e.kind == net::EntityKind::Player)
            for (Local& l : m_local)
                if (l.id == e.owner)
                    local = &l;
        auto it = m_health.find(e.id);
        const u16 before = it == m_health.end() ? e.health : it->second;
        m_health[e.id] = e.health;
        if (local) {
            if (e.health < before)
                local->hurt = 1.0f;
            local->health = e.health;
            local->maxHealth = e.maxHealth;
            local->breath = e.breath;
            local->food = e.food;
            local->shield = e.shield;
            local->blocking = e.blocking;
            local->xpLevel = e.xpLevel;
            local->xpBar = e.xpBar;
            continue;
        }
        if (e.health >= before)
            continue;
        Number n;
        m_jitter = mix64(m_jitter + e.id);
        const f32 jx = (static_cast<f32>(m_jitter & 255u) / 255.0f - 0.5f) * 0.4f;
        const f32 jz = (static_cast<f32>((m_jitter >> 8) & 255u) / 255.0f - 0.5f) * 0.4f;
        n.pos = e.position + vec3(jx, heightOf(e) + 0.25f, jz);
        n.amount = static_cast<u16>(before - e.health);
        // Monsters take gold numbers (Diablo), animals white, players red.
        n.color = e.kind == net::EntityKind::Monster ? creatures::rgba(255, 214, 90)
                  : e.kind == net::EntityKind::Player ? creatures::rgba(255, 90, 80)
                                                      : creatures::rgba(250, 250, 250);
        m_numbers.push_back(n);
    }
    for (net::EntityId id : u.despawned)
        m_health.erase(id);
    for (const net::EffectsSnapshot& fx : u.effects)
        for (Local& l : m_local)
            if (l.id == fx.player)
                l.effects = fx.effects;
}

void CombatView::updateLocal(u32 local, const items::ItemDesc* held, bool attacking, bool drawing,
                             const std::optional<EntityPick>& target, f32 dt) {
    if (local >= m_local.size())
        return;
    Local& l = m_local[local];
    const items::WeaponStats& w = held ? held->weaponOrFist() : items::kFistStats;
    l.target = target;
    l.cooldown = std::max(0.0f, l.cooldown - dt);
    if (w.type == items::WeaponClass::Bow) {
        l.drawFull = std::max(0.05f, w.cooldown);
        l.drawSeconds = drawing ? l.drawSeconds + dt : 0.0f;
        return;
    }
    l.drawSeconds = 0.0f;
    // The server swings only at something in reach; the client swings at the
    // air too, which is what the hand should do when you click.
    if (attacking && l.cooldown <= 0.0f) {
        l.cooldown = l.cooldownFull = std::max(0.05f, w.cooldown);
        l.weaponSwing = w.type != items::WeaponClass::None;
        ++l.swings;
    }
}

std::optional<EntityPick> nearestBoss(std::span<const creatures::SmoothedEntity> entities, vec3 position, f32 radius) {
    static const std::optional<creatures::ArchetypeId> boss = creatures::defaultCatalog().find("hollow_king");
    if (!boss)
        return std::nullopt;
    std::optional<EntityPick> best;
    for (const creatures::SmoothedEntity& s : entities) {
        const net::EntityState& e = s.state;
        if (e.archetype != *boss || e.health == 0 || !targetable(e.kind))
            continue;
        const f32 d = glm::length(e.position - position);
        if (d > radius || (best && best->distance <= d))
            continue;
        best = EntityPick{e.id, d, e.kind, e.archetype, e.health, e.maxHealth};
    }
    return best;
}

void CombatView::setBoss(u32 local, const std::optional<EntityPick>& boss) {
    if (local < m_local.size())
        m_local[local].boss = boss;
}

bool CombatView::updateEating(u32 local, const items::ItemDesc* held, bool eating, f32 dt) {
    if (local >= m_local.size())
        return false;
    Local& l = m_local[local];
    const bool drink = held && held->isDrinkable() && !held->isSplash();
    if (!eating || !held || (!held->isFood() && !drink)) {
        l.eatSeconds = 0.0f;
        return false;
    }
    l.eatFull = std::max(0.05f, drink ? held->drink.seconds : held->food.eatSeconds);
    l.eatSeconds += dt;
    if (l.eatSeconds < l.eatFull)
        return false;
    l.eatSeconds -= l.eatFull; // the server eats one and starts on the next while use stays held
    return true;
}

void CombatView::update(f32 dt) {
    for (Local& l : m_local)
        l.hurt = std::max(0.0f, l.hurt - dt * kHurtFade);
    for (Number& n : m_numbers)
        n.age += dt;
    std::erase_if(m_numbers, [](const Number& n) { return n.age >= kNumberSeconds; });
}

PlayerStatus CombatView::status(u32 local) const {
    PlayerStatus s;
    if (local >= m_local.size())
        return s;
    const Local& l = m_local[local];
    s.health = l.health;
    s.maxHealth = l.maxHealth;
    s.breath = l.breath;
    s.food = l.food;
    s.effects = l.effects;
    s.shield = l.shield;
    s.blocking = l.blocking;
    s.xpLevel = l.xpLevel;
    s.xpBar = l.xpBar;
    s.eating = l.eatSeconds > 0.0f ? std::min(1.0f, l.eatSeconds / l.eatFull) : 0.0f;
    s.hurt = l.hurt;
    // Only weapon swings show their cooldown: a fist or tool swung at the air
    // (holding left click at the sky or water) blinked a bar under the
    // crosshair that read as a loading bar (playtest 2026-12-15).
    s.attackReady = l.weaponSwing && l.cooldownFull > 0.0f
                        ? 1.0f - std::clamp(l.cooldown / l.cooldownFull, 0.0f, 1.0f)
                        : 1.0f;
    s.draw = l.drawSeconds > 0.0f ? std::min(1.0f, l.drawSeconds / l.drawFull) : 0.0f;
    if (const std::optional<EntityPick>& t = l.target ? l.target : l.boss) {
        s.targetArchetype = t->archetype;
        s.targetKind = t->kind;
        s.targetHealth = t->health;
        s.targetMaxHealth = t->maxHealth;
    }
    return s;
}

void CombatView::appendQuads(std::vector<render::WorldQuad>& out, std::span<const vec3> cameraRight,
                             std::span<const vec3> cameraPos) const {
    for (const Number& n : m_numbers) {
        const f32 t = n.age / kNumberSeconds;
        // Pop in big, settle, shrink away at the end.
        const f32 scale = (t < 0.1f ? 1.4f - 4.0f * t : 1.0f) * (t > 0.75f ? 1.0f - (t - 0.75f) * 3.2f : 1.0f);
        const vec3 base = n.pos + vec3(0.0f, kNumberRise * (1.0f - (1.0f - t) * (1.0f - t)), 0.0f);
        const std::string text = std::to_string(n.amount);
        const f32 g = kGlyph * scale;
        for (usize v = 0; v < cameraRight.size() && v < 32; ++v) {
            const vec3 right = cameraRight[v];
            const vec3 toCam = glm::normalize(cameraPos[v] - base);
            const vec3 up(0.0f, g * 0.5f, 0.0f);
            const f32 width = g * static_cast<f32>(text.size());
            for (u32 pass = 0; pass < 2; ++pass) {
                // Dark outline copy just behind, then the coloured digits.
                const vec3 shift = pass == 0 ? -toCam * 0.03f + right * (g * 0.09f) - vec3(0.0f, g * 0.09f, 0.0f)
                                             : vec3(0.0f);
                for (usize i = 0; i < text.size(); ++i) {
                    const vec3 c = base + shift + right * (-width * 0.5f + g * (static_cast<f32>(i) + 0.5f));
                    const vec3 r = right * (g * 0.5f);
                    const vec4 uv = render::fontGlyphUv(text[i]);
                    render::WorldQuad q;
                    q.pos = {c - r + up, c - r - up, c + r - up, c + r + up};
                    q.uv = {vec2(uv.x, uv.y), vec2(uv.x, uv.w), vec2(uv.z, uv.w), vec2(uv.z, uv.y)};
                    q.texture = render::UiTexture::Font;
                    q.color = pass == 0 ? creatures::rgba(40, 20, 16) : n.color;
                    q.viewMask = 1u << v;
                    out.push_back(q);
                }
            }
        }
    }
}

} // namespace dc::client
