// Server-side combat: melee, bows, arrows, loot (see combat.hpp).

#include "combat.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

#include "dc/core/hash.hpp"
#include "dc/core/log.hpp"
#include "dc/world/physics.hpp"
#include "dc/world/raycast.hpp"
#include "dc/items/enchant.hpp"
#include "dc/items/tools.hpp"

namespace dc::sim {
namespace {

constexpr f32 kTargetSlack = 0.2f;      // melee boxes are this much fatter than the body
constexpr u32 kMaxCleaveTargets = 4;
constexpr f32 kAimAssist = 0.17f;       // radians (~10 degrees): a near miss still connects
constexpr f32 kMinDraw = 0.15f;         // a tap does not shoot
constexpr f32 kArrowMinSpeed = 12.0f;   // m/s at kMinDraw
constexpr f32 kArrowMaxSpeed = 42.0f;   // m/s at full draw
constexpr f32 kArrowMaxFlight = 12.0f;  // seconds in the air before it is gone
constexpr f32 kArrowStep = 0.25f;       // metres per collision sub-step
constexpr f32 kArrowRadius = 0.05f;
constexpr f32 kLootPop = 3.0f;          // m/s upward pop of loot from a kill
constexpr f32 kLootPickupDelay = 0.4f;

vec3 eyeOf(const PlayerInfo& p) {
    const world::PlayerShape shape;
    const f32 eyeHeight =
        p.move.crouching ? shape.eyeHeight - (shape.height - shape.crouchHeight) : shape.eyeHeight;
    return p.move.position + vec3(0.0f, eyeHeight, 0.0f);
}

void playerBox(const PlayerInfo& p, vec3& lo, vec3& hi) {
    const world::PlayerShape shape;
    const f32 h = p.move.crouching ? shape.crouchHeight : shape.height;
    lo = p.move.position - vec3(shape.halfWidth, 0.0f, shape.halfWidth);
    hi = p.move.position + vec3(shape.halfWidth, h, shape.halfWidth);
}

} // namespace

Combat::Combat(const world::World& world, const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks,
               u64 seed)
    : m_world(world), m_config(config), m_creatures(creatures), m_hooks(std::move(hooks)),
      m_rng(mix64(seed ^ 0xC0B4A7ull)) {}

vec3 Combat::lookDir(f32 yaw, f32 pitch) {
    const f32 cp = std::cos(pitch);
    return {-std::sin(yaw) * cp, std::sin(pitch), -std::cos(yaw) * cp};
}

f32 Combat::rayBox(vec3 o, vec3 d, vec3 lo, vec3 hi) {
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

u16 Combat::roll(u16 lo, u16 hi) {
    m_rng = mix64(m_rng + 0x9E3779B97F4A7C15ull);
    if (hi <= lo)
        return lo;
    return static_cast<u16>(lo + m_rng % (u64{hi} - lo + 1));
}

Combat::PerPlayer& Combat::per(net::PlayerId id) {
    for (PerPlayer& p : m_players)
        if (p.id == id)
            return p;
    m_players.push_back({id, 0, false});
    return m_players.back();
}

void Combat::forget(net::PlayerId id) {
    std::erase_if(m_players, [id](const PerPlayer& p) { return p.id == id; });
}

u8 Combat::animOf(net::PlayerId id) const {
    for (const PerPlayer& p : m_players)
        if (p.id == id)
            return static_cast<u8>(p.swings & net::kAnimSwingMask);
    return 0;
}

const items::ItemDesc* Combat::heldDesc(const PlayerInfo& p) const {
    if (!m_config.content)
        return nullptr;
    const items::ItemStack& held = p.inventory.slot(p.selectedSlot);
    if (held.empty() || !m_config.content->items.valid(held.item))
        return nullptr;
    return &m_config.content->items.info(held.item);
}

bool Combat::blockedBetween(vec3 from, vec3 to) const {
    const vec3 d = to - from;
    const f32 len = glm::length(d);
    if (len < 1e-4f)
        return false;
    auto hit = world::raycastVoxels(world::Ray{from, d}, len, [this](ivec3 v) { return m_hooks.solid(v); },
                                    [](ivec3) { return world::kAir; });
    return hit.has_value();
}

void Combat::command(PlayerInfo& p, std::span<PlayerInfo> everyone, f32 yaw, const net::PlayerCommand& c, f32 dt) {
    PerPlayer& pp = per(p.id);
    const items::ItemDesc* desc = heldDesc(p);
    const items::WeaponStats& w = desc ? desc->weaponOrFist() : items::kFistStats;

    if (w.type == items::WeaponClass::Bow) {
        const bool hasAmmo = w.ammo == items::kNoItem || p.inventory.count(w.ammo) > 0;
        if (c.use && hasAmmo) {
            p.drawSeconds += dt;
        } else if (pp.usePrev && p.drawSeconds > 0.0f) {
            const f32 draw = std::min(1.0f, p.drawSeconds / std::max(0.05f, w.cooldown));
            if (draw >= kMinDraw && hasAmmo)
                fire(p, yaw, w, draw);
            p.drawSeconds = 0.0f;
        }
    } else {
        p.drawSeconds = 0.0f; // switched away from the bow: the draw is lost
        if (c.attack && p.attackCooldown <= 0.0f && swing(p, everyone, yaw, w)) {
            p.attackCooldown = w.cooldown;
            if (desc && desc->isWeapon())
                wear(p);
        }
    }
    pp.usePrev = c.use;
}

void Combat::wear(PlayerInfo& p) {
    if (!m_config.content)
        return;
    items::ItemStack held = p.inventory.slot(p.selectedSlot);
    if (held.empty())
        return;
    const bool broke = items::addWear(*m_config.content, held);
    p.inventory.setSlot(p.selectedSlot, broke ? items::ItemStack{} : held);
    if (m_hooks.inventoryChanged)
        m_hooks.inventoryChanged(p.id);
}

bool Combat::swing(PlayerInfo& p, std::span<PlayerInfo> everyone, f32 yaw, const items::WeaponStats& w) {
    const vec3 eye = eyeOf(p);
    const vec3 dir = lookDir(yaw, p.pitch);
    const f32 reach = w.reach;

    struct Candidate {
        net::EntityId creature = net::kInvalidEntity;
        PlayerInfo* player = nullptr;
        f32 distance = 0.0f;
        vec3 centre{0.0f};
        bool monster = false;
    };
    std::vector<Candidate> hits;

    // Within the crosshair (fattened box) or, for cleaving weapons, inside the arc.
    const f32 halfArc = glm::radians(w.arc * 0.5f);
    const vec2 flatDir = glm::length(vec2(dir.x, dir.z)) > 1e-4f ? glm::normalize(vec2(dir.x, dir.z)) : vec2(0.0f, -1.0f);
    const auto consider = [&](vec3 lo, vec3 hi, Candidate c) {
        const vec3 centre = (lo + hi) * 0.5f;
        const f32 t = rayBox(eye, dir, lo - vec3(kTargetSlack), hi + vec3(kTargetSlack));
        bool in = t >= 0.0f && t <= reach;
        f32 dist = t;
        if (!in) {
            // Aim assist: the box's nearest point to the look ray is just off the crosshair.
            const vec3 onRay = eye + dir * std::clamp(glm::dot(centre - eye, dir), 0.0f, reach);
            const vec3 near = glm::clamp(onRay, lo, hi);
            const f32 d = glm::distance(eye, near);
            if (d <= reach && d > 1e-4f && glm::dot(glm::normalize(near - eye), dir) >= std::cos(kAimAssist)) {
                in = true;
                dist = d;
            }
        }
        if (!in && halfArc > 0.0f) {
            const vec3 closest = glm::clamp(eye, lo, hi);
            const f32 d = glm::distance(eye, closest);
            const vec2 to(centre.x - eye.x, centre.z - eye.z);
            if (d <= reach && glm::length(to) > 1e-4f) {
                const f32 ang = std::acos(std::clamp(glm::dot(glm::normalize(to), flatDir), -1.0f, 1.0f));
                const bool vertical = centre.y > eye.y - 2.2f && centre.y < eye.y + 1.2f;
                in = ang <= halfArc && vertical;
                dist = d;
            }
        }
        if (!in || blockedBetween(eye, glm::clamp(eye + dir * std::max(dist, 0.0f), lo, hi)))
            return;
        c.distance = dist;
        c.centre = centre;
        hits.push_back(c);
    };

    m_creatures.query(eye, reach + 1.0f, m_targets);
    for (const creatures::Target& t : m_targets)
        if (t.kind != net::EntityKind::Npc)
            consider(t.min, t.max, {t.id, nullptr, 0.0f, {}, t.kind == net::EntityKind::Monster});
    if (m_config.pvp)
        for (PlayerInfo& o : everyone) {
            if (o.id == p.id)
                continue;
            vec3 lo, hi;
            playerBox(o, lo, hi);
            consider(lo, hi, {net::kInvalidEntity, &o, 0.0f, {}, false});
        }
    if (hits.empty())
        return false;
    std::sort(hits.begin(), hits.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
    const usize count = w.arc > 0.0f ? std::min<usize>(hits.size(), kMaxCleaveTargets) : 1;
    // Keen, Slayer and Gust on the held weapon.
    const items::ItemStack held = m_config.content ? p.inventory.slot(p.selectedSlot) : items::ItemStack{};
    const f32 knockback = w.knockback + items::enchantKnockbackBonus(held);
    for (usize i = 0; i < count; ++i) {
        const Candidate& c = hits[i];
        // Strength adds to every blow, weakness takes away (a blow can do nothing).
        const f32 bonus = items::enchantDamageBonus(held, c.monster);
        const i32 rolled = static_cast<i32>(roll(w.damageMin, w.damageMax)) + static_cast<i32>(std::lround(bonus)) +
                           items::meleeDamageBonus(p.effects);
        if (rolled <= 0)
            continue;
        const u16 dmg = static_cast<u16>(std::min(rolled, 0xFFFF));
        if (c.player) {
            if (m_hooks.shieldStops && m_hooks.shieldStops(*c.player, p.move.position, dmg,
                                                           w.type == items::WeaponClass::Axe))
                continue;
            const u32 deaths = c.player->deaths;
            m_hooks.damagePlayer(*c.player, dmg, creatures::DamageCause::Melee);
            if (m_hooks.stat) {
                m_hooks.stat(p.id, "damage_dealt", dmg);
                if (c.player->deaths != deaths)
                    m_hooks.stat(p.id, "player_kills", 1);
            }
            vec3 away = c.player->move.position - p.move.position;
            away.y = 0.0f;
            if (glm::length(away) > 1e-4f)
                c.player->move.velocity += glm::normalize(away) * knockback + vec3(0.0f, 3.0f, 0.0f);
            // Bramble on the victim's armour hurts the attacker.
            m_rng = mix64(m_rng + 0x9E3779B97F4A7C15ull);
            if (const u16 back = items::brambleDamage(c.player->inventory.armor(), m_rng))
                m_hooks.damagePlayer(p, back, creatures::DamageCause::Melee);
            continue;
        }
        creatures::Hit h;
        h.amount = dmg;
        h.cause = creatures::DamageCause::Melee;
        h.from = p.move.position;
        h.knockback = knockback;
        h.attacker = p.id;
        m_creatures.hit(c.creature, h);
        if (m_hooks.stat)
            m_hooks.stat(p.id, "damage_dealt", dmg);
    }
    return true;
}

void Combat::fire(PlayerInfo& p, f32 yaw, const items::WeaponStats& w, f32 draw) {
    const items::ItemStack bow = m_config.content ? p.inventory.slot(p.selectedSlot) : items::ItemStack{};
    // Endless: shooting needs an arrow but does not use it up.
    if (w.ammo != items::kNoItem && !items::enchantLevel(bow, items::EnchantId::Endless)) {
        if (!p.inventory.remove(w.ammo, 1))
            return;
        if (m_hooks.inventoryChanged)
            m_hooks.inventoryChanged(p.id);
    }
    PerPlayer& pp = per(p.id);
    ++pp.swings;
    wear(p);
    const vec3 dir = lookDir(yaw, p.pitch);
    Arrow a;
    a.p.entity = m_hooks.allocateId();
    a.p.position = eyeOf(p) + dir * 0.4f;
    a.p.velocity = dir * (kArrowMinSpeed + (kArrowMaxSpeed - kArrowMinSpeed) * draw);
    a.p.owner = p.id;
    a.p.item = w.ammo;
    const f32 full = static_cast<f32>(roll(w.damageMin, w.damageMax)) * items::bowDamageMultiplier(bow);
    a.p.damage = static_cast<u16>(std::max(1.0f, std::round(full * draw * draw)));
    a.knockback = (w.knockback + items::enchantKnockbackBonus(bow)) * draw;
    a.yaw = yaw;
    a.pitch = p.pitch;
    m_arrows.push_back(a);
}

void Combat::stepArrow(Arrow& a, std::span<PlayerInfo> players, f32 dt, bool& remove) {
    if (a.p.stuck) {
        a.stuckFor += dt;
        remove = a.stuckFor >= m_config.arrowStuckSeconds;
        return;
    }
    a.age += dt;
    if (a.age > kArrowMaxFlight) {
        remove = true;
        return;
    }
    a.p.velocity.y -= m_config.arrowGravity * dt;
    const vec3 delta = a.p.velocity * dt;
    const f32 len = glm::length(delta);
    if (len < 1e-6f)
        return;
    const vec3 dir = delta / len;
    a.yaw = std::atan2(-dir.x, -dir.z);
    a.pitch = std::asin(std::clamp(dir.y, -1.0f, 1.0f));

    // Creatures (and players with pvp) along the segment.
    m_creatures.query(a.p.position + delta * 0.5f, len * 0.5f + 1.0f, m_targets);
    f32 best = len + 1.0f;
    net::EntityId bestCreature = net::kInvalidEntity;
    PlayerInfo* bestPlayer = nullptr;
    for (const creatures::Target& t : m_targets) {
        if (t.kind == net::EntityKind::Npc)
            continue;
        const f32 hit = rayBox(a.p.position, dir, t.min - vec3(kArrowRadius), t.max + vec3(kArrowRadius));
        if (hit >= 0.0f && hit <= len && hit < best) {
            best = hit;
            bestCreature = t.id;
        }
    }
    if (m_config.pvp)
        for (PlayerInfo& o : players) {
            if (o.id == a.p.owner && a.age < 0.5f)
                continue;
            vec3 lo, hi;
            playerBox(o, lo, hi);
            const f32 hit = rayBox(a.p.position, dir, lo, hi);
            if (hit >= 0.0f && hit <= len && hit < best) {
                best = hit;
                bestPlayer = &o;
                bestCreature = net::kInvalidEntity;
            }
        }
    // Blocks.
    auto block = world::raycastVoxels(world::Ray{a.p.position, dir}, len, [this](ivec3 v) { return m_hooks.solid(v); },
                                      [](ivec3) { return world::kAir; });
    if (block && block->distance <= best) {
        a.p.position += dir * std::max(0.0f, block->distance - 0.05f);
        a.p.velocity = vec3(0.0f);
        a.p.stuck = true;
        return;
    }
    if (bestCreature != net::kInvalidEntity) {
        creatures::Hit h;
        h.amount = a.p.damage;
        h.cause = creatures::DamageCause::Projectile;
        h.from = a.p.position - dir * 2.0f;
        h.knockback = a.knockback;
        h.attacker = a.p.owner;
        m_creatures.hit(bestCreature, h);
        if (m_hooks.stat && a.p.owner != net::kInvalidPlayer)
            m_hooks.stat(a.p.owner, "damage_dealt", a.p.damage);
        remove = true;
        return;
    }
    if (bestPlayer) {
        if (m_hooks.shieldStops && m_hooks.shieldStops(*bestPlayer, a.p.position - dir * 2.0f, a.p.damage, false)) {
            remove = true; // deflected
            return;
        }
        const u32 deaths = bestPlayer->deaths;
        m_hooks.damagePlayer(*bestPlayer, a.p.damage, creatures::DamageCause::Projectile);
        if (m_hooks.stat && a.p.owner != net::kInvalidPlayer) {
            m_hooks.stat(a.p.owner, "damage_dealt", a.p.damage);
            if (bestPlayer->deaths != deaths)
                m_hooks.stat(a.p.owner, "player_kills", 1);
        }
        remove = true;
        return;
    }
    a.p.position += delta;
}

void Combat::tick(std::span<PlayerInfo> players, net::Tick, f32 dt) {
    for (PlayerInfo& p : players) {
        p.attackCooldown = std::max(0.0f, p.attackCooldown - dt);
        p.immuneSeconds = std::max(0.0f, p.immuneSeconds - dt);
    }
    for (usize i = 0; i < m_arrows.size();) {
        bool remove = false;
        stepArrow(m_arrows[i], players, dt, remove);
        if (remove) {
            m_despawned.push_back(m_arrows[i].p.entity);
            m_arrows[i] = m_arrows.back();
            m_arrows.pop_back();
        } else {
            ++i;
        }
    }

    // Kills: count them and drop loot.
    m_deaths.clear();
    m_creatures.drainDeaths(m_deaths);
    for (const creatures::Death& d : m_deaths) {
        if (d.killer == net::kInvalidPlayer)
            continue; // lava, suffocation: no loot (like block drops, loot needs a player)
        PlayerInfo* killer = nullptr;
        for (PlayerInfo& p : players)
            if (p.id == d.killer) {
                ++p.kills;
                killer = &p;
            }
        if (m_hooks.stat) {
            m_hooks.stat(d.killer, "mob_kills", 1);
            m_hooks.stat(d.killer, std::string("killed.") + m_creatures.catalog().get(d.archetype).name, 1);
        }
        if (!m_config.content || !m_hooks.spawnDropped || !m_config.rules.mobLoot)
            continue;
        const creatures::ArchetypeDesc& arch = m_creatures.catalog().get(d.archetype);
        const items::LootTable* table = m_config.content->lootFor(arch.name);
        // Experience: the loot table's, else monsters 5 and animals 1-3.
        if (m_hooks.dropXp) {
            i32 lo = 0, hi = 0;
            if (table && table->xpMax >= 0) {
                lo = table->xpMin;
                hi = table->xpMax;
            } else if (arch.kind == net::EntityKind::Monster) {
                lo = hi = 5;
            } else if (arch.kind == net::EntityKind::Creature) {
                lo = 1;
                hi = 3;
            }
            if (hi > 0) {
                const u16 xp = roll(static_cast<u16>(std::min(lo, hi)), static_cast<u16>(hi));
                if (xp > 0)
                    m_hooks.dropXp(d.position + vec3(0.0f, 0.5f, 0.0f), xp);
            }
        }
        if (!table)
            continue;
        // Plunder adds up to its level to every drop's count.
        const items::ItemStack weapon = killer ? killer->inventory.slot(killer->selectedSlot) : items::ItemStack{};
        for (const items::LootDrop& drop : table->drops) {
            m_rng = mix64(m_rng + 0x9E3779B97F4A7C15ull);
            const f32 r = static_cast<f32>(m_rng >> 40) * (1.0f / 16777216.0f);
            if (r >= drop.chance)
                continue;
            const u16 n = static_cast<u16>(roll(drop.min, drop.max) + items::plunderExtra(weapon, mix64(m_rng ^ 0x7101)));
            if (n == 0)
                continue;
            const f32 ang = static_cast<f32>(m_rng & 0xFFFF) * (6.2831853f / 65536.0f);
            m_hooks.spawnDropped(d.position + vec3(0.0f, 0.4f, 0.0f),
                                 vec3(std::cos(ang) * 1.2f, kLootPop, std::sin(ang) * 1.2f), {drop.item, n, 0},
                                 kLootPickupDelay);
        }
    }
}

void Combat::appendStates(std::vector<net::EntityState>& out) const {
    for (const Arrow& a : m_arrows) {
        net::EntityState e;
        e.id = a.p.entity;
        e.kind = net::EntityKind::Projectile;
        e.owner = a.p.owner;
        e.position = a.p.position;
        e.velocity = a.p.velocity;
        e.yaw = a.yaw;
        e.pitch = a.pitch;
        e.onGround = a.p.stuck;
        e.item = a.p.item;
        e.count = 1;
        out.push_back(e);
    }
}

void Combat::drainDespawned(std::vector<net::EntityId>& out) {
    out.insert(out.end(), m_despawned.begin(), m_despawned.end());
    m_despawned.clear();
}

std::vector<Sim::Projectile> Combat::projectiles() const {
    std::vector<Sim::Projectile> out;
    out.reserve(m_arrows.size());
    for (const Arrow& a : m_arrows)
        out.push_back(a.p);
    return out;
}

} // namespace dc::sim
