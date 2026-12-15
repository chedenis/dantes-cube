// Server-side status effects, potions and shields (see alchemy.hpp).

#include "alchemy.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "dc/core/hash.hpp"
#include "dc/items/hunger.hpp"
#include "dc/items/tools.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/raycast.hpp"

namespace dc::sim {
namespace {

constexpr f32 kSplashMaxFlight = 10.0f; // seconds
constexpr f32 kSplashRadiusBody = 0.15f;
constexpr f32 kOwnerGrace = 0.25f;      // a thrown potion ignores its thrower this long
constexpr f32 kShieldCreatureReach = 4.0f;
constexpr f32 kLeftoverPickupDelay = 0.5f;

vec3 eyeOf(const PlayerInfo& p) {
    const world::PlayerShape shape;
    const f32 eyeHeight =
        p.move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    return p.move.position + vec3(0.0f, eyeHeight, 0.0f);
}

vec3 lookDir(f32 yaw, f32 pitch) {
    const f32 cp = std::cos(pitch);
    return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

void playerBox(const PlayerInfo& p, vec3& lo, vec3& hi) {
    const world::PlayerShape shape;
    const f32 h = p.move.crouching ? shape.crouchHeight : shape.height;
    lo = p.move.position - vec3(shape.halfWidth, 0.0f, shape.halfWidth);
    hi = p.move.position + vec3(shape.halfWidth, h, shape.halfWidth);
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

bool Alchemy::isUndead(std::string_view archetype) {
    return archetype == "bone_knight" || archetype == "shade";
}

Alchemy::Alchemy(const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks, u64 seed)
    : m_config(config), m_creatures(creatures), m_hooks(std::move(hooks)), m_rng(mix64(seed ^ 0xA1C4E3ull)) {
    if (m_config.content) {
        m_glassBottle = m_config.content->items.find("glass_bottle").value_or(items::kNoItem);
        m_waterBottle = m_config.content->items.find("water_bottle").value_or(items::kNoItem);
    }
}

f32 Alchemy::roll() {
    m_rng = mix64(m_rng + 0x9E3779B97F4A7C15ull);
    return static_cast<f32>(m_rng >> 40) * (1.0f / 16777216.0f);
}

Alchemy::PerPlayer& Alchemy::per(net::PlayerId id) {
    for (PerPlayer& p : m_players)
        if (p.id == id)
            return p;
    m_players.push_back({});
    m_players.back().id = id;
    return m_players.back();
}

void Alchemy::forget(net::PlayerId id) {
    std::erase_if(m_players, [id](const PerPlayer& p) { return p.id == id; });
}

const items::ItemDesc* Alchemy::heldDesc(const PlayerInfo& p) const {
    if (!m_config.content)
        return nullptr;
    const items::ItemStack& held = p.inventory.slot(p.selectedSlot);
    if (held.empty() || !m_config.content->items.valid(held.item))
        return nullptr;
    return &m_config.content->items.info(held.item);
}

items::ItemId Alchemy::shieldOf(const PlayerInfo& p) const {
    if (!m_config.content)
        return items::kNoItem;
    const items::ItemRegistry& reg = m_config.content->items;
    const items::ItemStack& off = p.inventory.offhand();
    if (!off.empty() && reg.valid(off.item) && reg.info(off.item).isShield())
        return off.item;
    const items::ItemStack& held = p.inventory.slot(p.selectedSlot);
    if (!held.empty() && reg.valid(held.item) && reg.info(held.item).isShield())
        return held.item;
    return items::kNoItem;
}

bool Alchemy::blocking(const PlayerInfo& p) const {
    const items::ItemId s = shieldOf(p);
    if (s == items::kNoItem || p.shieldDisabledSeconds > 0.0f)
        return false;
    return p.shieldUpSeconds >= m_config.content->items.info(s).shield.raiseSeconds;
}

void Alchemy::prepareMove(PlayerInfo& p) const {
    f32 speed = items::moveSpeedScale(p.effects);
    if (p.shieldUpSeconds > 0.0f) {
        const items::ItemId s = shieldOf(p);
        if (s != items::kNoItem)
            speed *= m_config.content->items.info(s).shield.moveScale;
    }
    p.move.speedScale = speed;
    p.move.jumpScale = items::jumpVelocityScale(p.effects);
    p.move.slowFalling = p.effects.has(items::EffectType::SlowFalling);
}

void Alchemy::command(PlayerInfo& p, f32 yaw, const net::PlayerCommand& c, f32 dt) {
    PerPlayer& pp = per(p.id);
    pp.yaw = yaw;
    const bool pressed = c.use && !pp.usePrev;
    pp.usePrev = c.use;
    if (!m_config.content)
        return;
    const items::ItemDesc* d = heldDesc(p);
    const items::ItemId held = p.inventory.slot(p.selectedSlot).item;
    bool usesHeld = false; // the held item has its own use (so the shield stays down)
    bool drinking = false;
    if (d) {
        if (d->isDrinkable()) {
            usesHeld = true;
            if (c.use) {
                drinking = true;
                if (pp.drinking != held) {
                    pp.drinking = held;
                    pp.drinkSeconds = 0.0f;
                }
                pp.drinkSeconds += dt;
                if (pp.drinkSeconds + dt * 0.5f >= d->drink.seconds) {
                    pp.drinkSeconds = 0.0f;
                    finishDrink(p, *d);
                }
            }
        } else if (d->isSplash()) {
            usesHeld = true;
            if (pressed)
                throwSplash(p, yaw, held);
        } else if (held == m_glassBottle) {
            usesHeld = true;
            if (pressed)
                fillBottle(p, yaw);
        } else if (d->kind == items::ItemKind::Block || d->isFood() || d->weapon.type == items::WeaponClass::Bow ||
                   d->tool.type == items::ToolType::Hoe) {
            usesHeld = true; // placing, eating, drawing, tilling
        }
    }
    if (!drinking) {
        pp.drinking = items::kNoItem;
        pp.drinkSeconds = 0.0f;
    }
    const bool canRaise = c.use && !usesHeld && c.edit.kind != net::EditKind::Place &&
                          shieldOf(p) != items::kNoItem && p.shieldDisabledSeconds <= 0.0f;
    p.shieldUpSeconds = canRaise ? p.shieldUpSeconds + dt : 0.0f;
}

void Alchemy::consumeHeld(PlayerInfo& p, items::ItemId leftover) {
    items::ItemStack st = p.inventory.slot(p.selectedSlot);
    if (st.empty())
        return;
    st.count = static_cast<u16>(st.count - 1);
    if (st.count == 0) {
        st = leftover != items::kNoItem ? items::ItemStack{leftover, 1, 0, 0} : items::ItemStack{};
        p.inventory.setSlot(p.selectedSlot, st);
    } else {
        p.inventory.setSlot(p.selectedSlot, st);
        if (leftover != items::kNoItem && p.inventory.add(m_config.content->items, {leftover, 1, 0, 0}) > 0 &&
            m_hooks.spawnDropped)
            m_hooks.spawnDropped(eyeOf(p) - vec3(0.0f, 0.4f, 0.0f), vec3(0.0f, 1.0f, 0.0f), {leftover, 1, 0, 0},
                                 kLeftoverPickupDelay);
    }
    if (m_hooks.inventoryChanged)
        m_hooks.inventoryChanged(p.id);
}

void Alchemy::finishDrink(PlayerInfo& p, const items::ItemDesc& d) {
    applyItemEffects(p, d);
    consumeHeld(p, d.drink.leftover);
}

void Alchemy::applyItemEffects(PlayerInfo& p, const items::ItemDesc& d) {
    if (d.drink.clearsEffects) // milk: clears first, then any effects of its own
        items::clearEffects(p.effects);
    for (const items::EffectGrant& g : d.effects)
        if (g.chance >= 1.0f || roll() < g.chance)
            applyToPlayer(p, g, 1.0f);
}

void Alchemy::applyToPlayer(PlayerInfo& p, const items::EffectGrant& g, f32 potency) {
    const items::EffectStep step = items::applyEffect(p.effects, g, potency, false);
    if (step.heal > 0)
        p.health = static_cast<u16>(std::min<u32>(p.maxHealth, u32{p.health} + step.heal));
    if (step.damage > 0 && m_hooks.damagePlayer)
        m_hooks.damagePlayer(p, step.damage, creatures::DamageCause::Generic);
}

void Alchemy::applyToCreature(net::EntityId id, const items::EffectGrant& g, f32 potency, net::PlayerId source) {
    const std::optional<creatures::CreatureInfo> info = m_creatures.info(id);
    if (!info)
        return;
    const bool undead = isUndead(m_creatures.catalog().get(info->state.archetype).name);
    CreatureEffects& ce = m_creatureEffects[id];
    if (source != net::kInvalidPlayer)
        ce.source = source;
    const items::EffectStep step = items::applyEffect(ce.state, g, potency, undead);
    if (step.damage > 0) {
        creatures::Hit h;
        h.amount = step.damage;
        h.cause = creatures::DamageCause::Generic;
        h.from = info->state.position;
        h.attacker = ce.source;
        m_creatures.hit(id, h);
    }
    if (!ce.state.any())
        m_creatureEffects.erase(id);
}

bool Alchemy::applyEffect(std::span<PlayerInfo> players, net::EntityId target, const items::EffectGrant& g,
                          f32 potency, net::PlayerId source) {
    if (g.type == items::EffectType::None)
        return false;
    for (PlayerInfo& p : players)
        if (p.entity == target) {
            applyToPlayer(p, g, potency);
            return true;
        }
    if (!m_creatures.info(target))
        return false;
    applyToCreature(target, g, potency, source);
    return true;
}

const items::EffectState* Alchemy::effectsOf(std::span<const PlayerInfo> players, net::EntityId target) const {
    for (const PlayerInfo& p : players)
        if (p.entity == target)
            return p.effects.any() ? &p.effects : nullptr;
    auto it = m_creatureEffects.find(target);
    return it == m_creatureEffects.end() ? nullptr : &it->second.state;
}

void Alchemy::clear(std::span<PlayerInfo> players, net::EntityId target) {
    for (PlayerInfo& p : players)
        if (p.entity == target)
            items::clearEffects(p.effects);
    m_creatureEffects.erase(target);
}

u16 Alchemy::filterDamage(PlayerInfo& p, u16 amount, creatures::DamageCause cause) {
    const bool fire = cause == creatures::DamageCause::Lava || cause == creatures::DamageCause::Fire;
    const f32 scale = items::damageTakenScale(p.effects, fire);
    if (scale >= 1.0f || amount == 0)
        return amount;
    if (scale <= 0.0f)
        return 0;
    f32& carry = per(p.id).damageCarry;
    carry += static_cast<f32>(amount) * scale;
    const f32 whole = std::floor(carry + 1e-4f);
    carry -= whole;
    return static_cast<u16>(std::min(whole, 65535.0f));
}

bool Alchemy::shieldStops(PlayerInfo& p, vec3 from, u16 amount, bool axe) {
    if (!blocking(p))
        return false;
    const vec3 face = lookDir(per(p.id).yaw, 0.0f);
    vec3 to = from - p.move.position;
    to.y = 0.0f;
    const items::ItemId shield = shieldOf(p);
    const items::ShieldStats& s = m_config.content->items.info(shield).shield;
    if (glm::length(to) > 1e-3f) {
        const f32 cosAng = glm::dot(glm::normalize(to), face);
        if (cosAng < std::cos(glm::radians(s.arc * 0.5f)))
            return false;
    }
    // Wear the shield that stopped it (offhand first).
    const u32 slot = p.inventory.offhand().item == shield ? items::kOffhandSlot : p.selectedSlot;
    items::ItemStack st = p.inventory.slot(slot);
    const bool broke = items::addWear(*m_config.content, st, static_cast<u16>(1u + amount));
    p.inventory.setSlot(slot, broke ? items::ItemStack{} : st);
    if (axe) {
        p.shieldDisabledSeconds = s.disableSeconds;
        p.shieldUpSeconds = 0.0f;
    }
    if (m_hooks.inventoryChanged)
        m_hooks.inventoryChanged(p.id);
    return true;
}

bool Alchemy::shieldStopsCreature(PlayerInfo& p, u16 amount) {
    if (!blocking(p))
        return false;
    const vec3 centre = p.move.position + vec3(0.0f, 0.9f, 0.0f);
    m_creatures.query(centre, kShieldCreatureReach, m_targets);
    const creatures::Target* best = nullptr;
    f32 bestD = std::numeric_limits<f32>::max();
    for (const creatures::Target& t : m_targets) {
        if (t.kind != net::EntityKind::Monster)
            continue;
        const f32 d = glm::distance(centre, (t.min + t.max) * 0.5f);
        if (d < bestD) {
            bestD = d;
            best = &t;
        }
    }
    if (!best)
        return false;
    return shieldStops(p, (best->min + best->max) * 0.5f, amount, false);
}

void Alchemy::throwSplash(PlayerInfo& p, f32 yaw, items::ItemId item) {
    const vec3 dir = lookDir(yaw, p.pitch);
    Splash s;
    s.entity = m_hooks.allocateId();
    s.position = eyeOf(p) + dir * 0.5f;
    s.velocity = dir * m_config.splashThrowSpeed + vec3(0.0f, 1.5f, 0.0f);
    s.owner = p.id;
    s.item = item;
    m_splashes.push_back(s);
    consumeHeld(p, items::kNoItem);
}

bool Alchemy::fillBottle(PlayerInfo& p, f32 yaw) {
    if (m_waterBottle == items::kNoItem || !m_hooks.fluid)
        return false;
    const vec3 eye = eyeOf(p);
    const vec3 dir = lookDir(yaw, p.pitch);
    for (f32 t = 0.1f; t <= m_config.maxReach; t += 0.1f) {
        const ivec3 v = world::voxelAt(eye + dir * t);
        if (m_hooks.fluid(v) == world::Fluid::Water) {
            consumeHeld(p, m_waterBottle);
            return true;
        }
        if (m_hooks.solid(v))
            return false;
    }
    return false;
}

void Alchemy::burst(const Splash& s, vec3 at, std::span<PlayerInfo> players, net::EntityId directCreature,
                    const PlayerInfo* directPlayer) {
    if (!m_config.content || !m_config.content->items.valid(s.item))
        return;
    const items::ItemDesc& d = m_config.content->items.info(s.item);
    const f32 r = std::max(0.1f, m_config.splashRadius);
    bool harmful = false;
    for (const items::EffectGrant& g : d.effects)
        harmful |= items::isHarmful(g.type);
    for (PlayerInfo& p : players) {
        const vec3 centre = p.move.position + vec3(0.0f, 0.9f, 0.0f);
        const f32 dist = glm::distance(centre, at);
        if (dist > r && &p != directPlayer)
            continue;
        const f32 potency = &p == directPlayer ? 1.0f : 1.0f - dist / r;
        for (const items::EffectGrant& g : d.effects)
            applyToPlayer(p, g, potency);
    }
    m_creatures.query(at, r, m_targets);
    const std::vector<creatures::Target> targets = m_targets; // applying may query again
    for (const creatures::Target& t : targets) {
        if (t.kind == net::EntityKind::Npc && harmful)
            continue; // townsfolk are never hurt
        const vec3 centre = (t.min + t.max) * 0.5f;
        const f32 dist = glm::distance(centre, at);
        const f32 potency = t.id == directCreature ? 1.0f : std::max(0.0f, 1.0f - dist / r);
        if (potency <= 0.0f)
            continue;
        for (const items::EffectGrant& g : d.effects)
            applyToCreature(t.id, g, potency, s.owner);
    }
}

void Alchemy::stepSplash(Splash& s, std::span<PlayerInfo> players, f32 dt, bool& remove) {
    s.age += dt;
    if (s.age > kSplashMaxFlight) {
        remove = true;
        return;
    }
    s.velocity.y -= m_config.arrowGravity * dt;
    const vec3 delta = s.velocity * dt;
    const f32 len = glm::length(delta);
    if (len < 1e-6f)
        return;
    const vec3 dir = delta / len;
    f32 best = len + 1.0f;
    net::EntityId creature = net::kInvalidEntity;
    PlayerInfo* player = nullptr;
    m_creatures.query(s.position + delta * 0.5f, len * 0.5f + 1.0f, m_targets);
    for (const creatures::Target& t : m_targets) {
        const f32 hit = rayBox(s.position, dir, t.min - vec3(kSplashRadiusBody), t.max + vec3(kSplashRadiusBody));
        if (hit >= 0.0f && hit <= len && hit < best) {
            best = hit;
            creature = t.id;
        }
    }
    for (PlayerInfo& o : players) {
        if (o.id == s.owner && s.age < kOwnerGrace)
            continue;
        vec3 lo, hi;
        playerBox(o, lo, hi);
        const f32 hit = rayBox(s.position, dir, lo - vec3(kSplashRadiusBody), hi + vec3(kSplashRadiusBody));
        if (hit >= 0.0f && hit <= len && hit < best) {
            best = hit;
            player = &o;
            creature = net::kInvalidEntity;
        }
    }
    auto block = world::raycastVoxels(world::Ray{s.position, dir}, len, [this](ivec3 v) { return m_hooks.solid(v); },
                                      [](ivec3) { return world::kAir; });
    if (block && block->distance <= best) {
        const vec3 at = s.position + dir * std::max(0.0f, block->distance - 0.05f);
        burst(s, at, players, net::kInvalidEntity, nullptr);
        remove = true;
        return;
    }
    if (creature != net::kInvalidEntity || player) {
        burst(s, s.position + dir * best, players, creature, player);
        remove = true;
        return;
    }
    s.position += delta;
}

void Alchemy::tick(std::span<PlayerInfo> players, f32 dt) {
    for (PlayerInfo& p : players) {
        p.shieldDisabledSeconds = std::max(0.0f, p.shieldDisabledSeconds - dt);
        if (!p.effects.any())
            continue;
        const items::EffectStep step = items::stepEffects(p.effects, dt, p.health);
        if (step.heal > 0 && p.health > 0)
            p.health = static_cast<u16>(std::min<u32>(p.maxHealth, u32{p.health} + step.heal));
        if (step.damage > 0 && m_hooks.damagePlayer)
            m_hooks.damagePlayer(p, step.damage, creatures::DamageCause::Generic);
        if (step.exhaustion > 0.0f && m_config.hunger && m_config.content)
            items::addExhaustion(p.hunger, step.exhaustion);
    }
    for (auto it = m_creatureEffects.begin(); it != m_creatureEffects.end();) {
        const std::optional<creatures::CreatureInfo> info = m_creatures.info(it->first);
        if (!info) {
            it = m_creatureEffects.erase(it);
            continue;
        }
        const items::EffectStep step = items::stepEffects(it->second.state, dt, info->state.health);
        if (step.damage > 0) {
            creatures::Hit h;
            h.amount = step.damage;
            h.cause = creatures::DamageCause::Generic;
            h.from = info->state.position;
            h.attacker = it->second.source;
            m_creatures.hit(it->first, h);
        }
        if (!it->second.state.any())
            it = m_creatureEffects.erase(it);
        else
            ++it;
    }
    for (usize i = 0; i < m_splashes.size();) {
        bool remove = false;
        stepSplash(m_splashes[i], players, dt, remove);
        if (remove) {
            m_despawned.push_back(m_splashes[i].entity);
            m_splashes[i] = m_splashes.back();
            m_splashes.pop_back();
        } else {
            ++i;
        }
    }
}

void Alchemy::decorate(std::span<const PlayerInfo> players, std::vector<net::EntityState>& entities) const {
    for (net::EntityState& e : entities) {
        if (e.kind == net::EntityKind::Player) {
            for (const PlayerInfo& p : players)
                if (p.entity == e.id) {
                    e.effects = p.effects.mask();
                    if (m_config.content) {
                        const items::ItemStack& off = p.inventory.offhand();
                        e.shield = off.item;
                        e.blocking = blocking(p);
                    }
                    break;
                }
        } else if (e.kind == net::EntityKind::Monster || e.kind == net::EntityKind::Creature ||
                   e.kind == net::EntityKind::Npc) {
            auto it = m_creatureEffects.find(e.id);
            if (it != m_creatureEffects.end())
                e.effects = it->second.state.mask();
        }
    }
}

void Alchemy::appendStates(std::vector<net::EntityState>& out) const {
    for (const Splash& s : m_splashes) {
        net::EntityState e;
        e.id = s.entity;
        e.kind = net::EntityKind::Projectile;
        e.owner = s.owner;
        e.position = s.position;
        e.velocity = s.velocity;
        const f32 len = glm::length(s.velocity);
        if (len > 1e-4f) {
            const vec3 dir = s.velocity / len;
            e.yaw = std::atan2(-dir.x, -dir.z);
            e.pitch = std::asin(std::clamp(dir.y, -1.0f, 1.0f));
        }
        e.item = s.item;
        e.count = 1;
        out.push_back(e);
    }
}

void Alchemy::drainDespawned(std::vector<net::EntityId>& out) {
    out.insert(out.end(), m_despawned.begin(), m_despawned.end());
    m_despawned.clear();
}

void Alchemy::effectUpdates(std::span<const PlayerInfo> players, std::vector<net::EffectsSnapshot>& out) {
    for (const PlayerInfo& p : players) {
        net::EffectsSnapshot snap;
        snap.player = p.id;
        for (u32 i = 1; i < items::kEffectCount; ++i) {
            const items::ActiveEffect& e = p.effects.effects[i];
            if (e.active())
                snap.effects.push_back({static_cast<u8>(i), e.amplifier,
                                        static_cast<u16>(std::min(std::ceil(e.seconds), 65535.0f))});
        }
        PerPlayer& pp = per(p.id);
        if (pp.everSent && pp.sent == snap)
            continue;
        pp.everSent = true;
        pp.sent = snap;
        out.push_back(std::move(snap));
    }
}

} // namespace dc::sim
