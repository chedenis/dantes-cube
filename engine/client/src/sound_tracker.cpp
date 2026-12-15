#include "sound_tracker.hpp"

#include "dc/items/inventory.hpp"

#include <algorithm>
#include <cmath>

#include "dc/world/coords.hpp"
#include "dc/world/fluid.hpp"

namespace dc::client {

namespace {

constexpr f32 kTeleportMetres = 2.0f;   // horizontal jump per update treated as a teleport
constexpr f32 kSplashFallSpeed = 2.0f;
constexpr f32 kSwimMinSpeed = 0.5f;
constexpr f32 kArrowFlying = 2.0f;
constexpr f32 kArrowStopped = 0.5f;
constexpr f32 kBodyCentre = 0.9f;       // feet to the middle of a player

bool isCreature(net::EntityKind k) {
    return k == net::EntityKind::Creature || k == net::EntityKind::Monster || k == net::EntityKind::Npc;
}

u32 hash32(u32 x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return x;
}

vec3 centre(ivec3 v) { return vec3(v) + vec3(0.5f); }

f32 horizontal(vec3 v) { return std::sqrt(v.x * v.x + v.z * v.z); }

} // namespace

SoundTracker::SoundTracker(const world::BlockRegistry& registry, BlockLookup lookup)
    : m_registry(&registry), m_lookup(std::move(lookup)) {
    m_events.reserve(256);
    m_pending.reserve(16);
    m_entities.reserve(512);
}

void SoundTracker::beginFrame() {
    m_events.clear();
    m_events.insert(m_events.end(), m_pending.begin(), m_pending.end());
    m_pending.clear();
}

void SoundTracker::setLocalPlayers(std::span<const net::PlayerId> ids) {
    m_local.resize(ids.size());
    for (usize i = 0; i < ids.size(); ++i)
        m_local[i].id = ids[i];
}

f32 SoundTracker::idleDelay(net::EntityId id, u32 call) {
    const u32 h = hash32(id * 0x9e3779b9u ^ hash32(call + 0x51ed27u));
    const f32 t = static_cast<f32>(h >> 8) / static_cast<f32>(1u << 24);
    return kIdleMinSeconds + (kIdleMaxSeconds - kIdleMinSeconds) * t;
}

u32 SoundTracker::localIndex(net::PlayerId owner) const {
    if (owner == net::kInvalidPlayer)
        return kNoLocalPlayer;
    for (usize i = 0; i < m_local.size(); ++i)
        if (m_local[i].id == owner)
            return static_cast<u32>(i);
    return kNoLocalPlayer;
}

u32 SoundTracker::nearestLocal(vec3 at, f32 maxDistance) const {
    u32 best = kNoLocalPlayer;
    f32 bestD2 = maxDistance * maxDistance;
    for (usize i = 0; i < m_local.size(); ++i) {
        if (!m_local[i].hasFeet)
            continue;
        const vec3 d = at - (m_local[i].feet + vec3(0.0f, kBodyCentre, 0.0f));
        const f32 d2 = glm::dot(d, d);
        if (d2 <= bestD2) {
            bestD2 = d2;
            best = static_cast<u32>(i);
        }
    }
    return best;
}

bool SoundTracker::playerNear(vec3 at, f32 maxDistance) const {
    if (nearestLocal(at, maxDistance) != kNoLocalPlayer)
        return true;
    const f32 max2 = maxDistance * maxDistance;
    for (const Tracked& t : m_entities) {
        if (t.state.kind != net::EntityKind::Player)
            continue; // replicated players, our own included (same place, give or take latency)
        const vec3 d = at - (t.state.position + vec3(0.0f, kBodyCentre, 0.0f));
        if (glm::dot(d, d) <= max2)
            return true;
    }
    return false;
}

world::Fluid SoundTracker::fluidAt(vec3 p) const {
    const world::BlockId b = block(world::voxelAt(p));
    return b < m_registry->size() ? m_registry->info(b).fluid : world::Fluid::None;
}

world::BlockId SoundTracker::groundBlock(vec3 feet) const {
    const ivec3 v = world::voxelAt(feet - vec3(0.0f, 0.1f, 0.0f));
    const world::BlockId b = block(v);
    if (b != world::kAir && b < m_registry->size() && !world::isPureFluid(m_registry->info(b)))
        return b;
    const world::BlockId below = block(v - ivec3(0, 1, 0));
    if (below < m_registry->size() && m_registry->isSolid(below))
        return below;
    return world::kAir;
}

void SoundTracker::blockEvent(SoundKind kind, ivec3 voxel, world::BlockId b, u32 local) {
    SoundEvent e;
    e.kind = kind;
    e.position = centre(voxel);
    e.block = b;
    e.local = local;
    raise(e);
}

void SoundTracker::walk(Walker& w, vec3 feet, vec3 velocity, bool onGround, f32 dt, u32 local,
                        net::EntityKind kind) {
    const world::Fluid fluid = fluidAt(feet + vec3(0.0f, 0.5f, 0.0f));
    const bool inFluid = fluid != world::Fluid::None;
    if (!w.has) {
        w = Walker{};
        w.has = true;
        w.last = feet;
        w.onGround = onGround;
        w.inFluid = inFluid;
        w.peakY = feet.y;
        return;
    }
    SoundEvent e;
    e.local = local;
    e.entity = kind;
    e.position = feet;

    const f32 moved = horizontal(feet - w.last);
    const bool teleport = moved > kTeleportMetres;
    if (teleport) {
        w.stride = kStrideMetres * 0.5f;
        w.peakY = feet.y;
        w.minVy = 0.0f;
    }

    // Into water or lava from the air.
    if (inFluid && !w.inFluid && !teleport && (!w.onGround || velocity.y < -kSplashFallSpeed)) {
        e.kind = SoundKind::Splash;
        e.block = block(world::voxelAt(feet + vec3(0.0f, 0.5f, 0.0f)));
        raise(e);
        w.swim = 0.0f;
    }
    if (inFluid) {
        const f32 speed = glm::length(velocity);
        if (speed > kSwimMinSpeed) {
            w.swim += dt;
            if (w.swim >= kSwimSeconds) {
                w.swim -= kSwimSeconds;
                e.kind = SoundKind::Swim;
                e.block = block(world::voxelAt(feet + vec3(0.0f, 0.5f, 0.0f)));
                raise(e);
            }
        }
    }

    if (!onGround) {
        if (w.onGround || teleport) { // took off
            w.peakY = feet.y;
            w.minVy = 0.0f;
            w.airTime = 0.0f;
        }
        w.peakY = std::max(w.peakY, feet.y);
        w.minVy = std::min(w.minVy, velocity.y);
        w.airTime += dt;
    } else if (!w.onGround && !teleport) { // landed
        const f32 fall = w.peakY - feet.y;
        if (!inFluid) {
            if (fall > kLandFall || -w.minVy > kLandSpeed) {
                e.kind = SoundKind::Land;
                e.block = groundBlock(feet);
                raise(e);
                w.stride = kStrideMetres;
            } else if (w.airTime >= kLandStepAir) {
                e.kind = SoundKind::Footstep;
                e.block = groundBlock(feet);
                raise(e);
                w.stride = kStrideMetres;
            }
        }
        w.minVy = 0.0f;
        w.airTime = 0.0f;
    } else if (!inFluid && !teleport) { // walking
        w.stride -= moved;
        if (w.stride <= 0.0f) {
            w.stride = std::max(w.stride + kStrideMetres, 0.0f);
            e.kind = SoundKind::Footstep;
            e.block = groundBlock(feet);
            raise(e);
        }
    }
    w.last = feet;
    w.onGround = onGround;
    w.inFluid = inFluid;
}

void SoundTracker::observe(const net::ServerUpdate& u) {
    // Disappearances first: the despawned list names entities gone this tick.
    for (const net::EntityId id : u.despawned) {
        auto it = std::lower_bound(m_entities.begin(), m_entities.end(), id,
                                   [](const Tracked& t, net::EntityId x) { return t.state.id < x; });
        if (it == m_entities.end() || it->state.id != id)
            continue;
        vanished(*it);
        m_entities.erase(it);
    }
    if (u.tick < m_lastTick)
        return; // stale: the world ignores its entities too
    m_lastTick = u.tick;
    for (const net::EntityState& e : u.entities) {
        auto it = std::lower_bound(m_entities.begin(), m_entities.end(), e.id,
                                   [](const Tracked& t, net::EntityId x) { return t.state.id < x; });
        if (it == m_entities.end() || it->state.id != e.id) {
            Tracked t;
            t.state = e;
            t.tick = u.tick;
            t.idle = idleDelay(e.id, 0);
            t.dead = isCreature(e.kind) && e.health == 0 && e.maxHealth > 0;
            if (e.kind == net::EntityKind::Player && localIndex(e.owner) == kNoLocalPlayer)
                walk(t.walker, e.position, e.velocity, e.onGround, 0.0f, kNoLocalPlayer, e.kind);
            m_entities.insert(it, t);
            continue;
        }
        const f32 dt = std::min(static_cast<f32>(u.tick - std::min(u.tick, it->tick)) * m_tickSeconds, 0.5f);
        seen(*it, e, dt);
        it->tick = u.tick;
    }
}

void SoundTracker::seen(Tracked& t, const net::EntityState& now, f32 dt) {
    const net::EntityState& was = t.state;
    SoundEvent e;
    e.position = now.position;
    e.entity = now.kind;
    e.archetype = now.archetype;
    const u32 local = now.kind == net::EntityKind::Player ? localIndex(now.owner) : kNoLocalPlayer;

    if (now.kind == net::EntityKind::Player) {
        if (local == kNoLocalPlayer) { // local players move, swing and draw by prediction
            walk(t.walker, now.position, now.velocity, now.onGround, dt, kNoLocalPlayer, now.kind);
            const vec3 eye = now.position + vec3(0.0f, 1.6f, 0.0f);
            if ((was.anim & net::kAnimSwingMask) != (now.anim & net::kAnimSwingMask)) {
                e.kind = SoundKind::Swing;
                e.position = eye;
                raise(e);
            }
            const bool drew = (was.anim & net::kAnimDrawingBow) != 0;
            const bool draws = (now.anim & net::kAnimDrawingBow) != 0;
            if (drew != draws) {
                e.kind = draws ? SoundKind::BowDraw : SoundKind::BowShoot;
                e.position = eye;
                raise(e);
            }
        }
        if (now.health < was.health) {
            e.kind = now.health == 0 ? SoundKind::PlayerDeath : SoundKind::PlayerHurt;
            e.position = now.position + vec3(0.0f, kBodyCentre, 0.0f);
            e.local = local;
            raise(e);
        }
    } else if (isCreature(now.kind)) {
        if (now.health < was.health) {
            const vec3 at = now.position + vec3(0.0f, 0.5f, 0.0f);
            if (playerNear(at, kMeleeReach)) {
                SoundEvent hit = e;
                hit.kind = SoundKind::MeleeHit;
                hit.position = at;
                hit.local = nearestLocal(at, kMeleeReach);
                raise(hit);
            }
            if (now.health == 0) {
                if (!t.dead) {
                    e.kind = SoundKind::CreatureDeath;
                    raise(e);
                }
                t.dead = true;
            } else {
                e.kind = SoundKind::CreatureHurt;
                raise(e);
            }
        } else if (now.health > 0) {
            t.dead = false;
        }
    } else if (now.kind == net::EntityKind::Projectile) {
        const f32 before = glm::length(was.velocity);
        const f32 after = glm::length(now.velocity);
        if (!t.stopped && before > kArrowFlying && after < kArrowStopped) {
            Tracked hit = t;
            hit.state.position = now.position;
            hit.state.velocity = was.velocity;
            vanished(hit); // same sound as disappearing in flight
            t.stopped = true;
        } else if (after > kArrowFlying) {
            t.stopped = false;
        }
    }
    t.state = now;
}

void SoundTracker::vanished(const Tracked& t) {
    const net::EntityState& s = t.state;
    SoundEvent e;
    e.position = s.position;
    e.entity = s.kind;
    e.archetype = s.archetype;
    if (s.kind == net::EntityKind::Item || s.kind == net::EntityKind::XpOrb) {
        const u32 local = nearestLocal(s.position, kPickupDistance);
        if (local == kNoLocalPlayer)
            return;
        e.kind = SoundKind::ItemPickup;
        e.local = local;
        raise(e);
    } else if (isCreature(s.kind)) {
        if (s.health == 0 && s.maxHealth > 0 && !t.dead) {
            e.kind = SoundKind::CreatureDeath;
            raise(e);
        }
    } else if (s.kind == net::EntityKind::Projectile) {
        if (m_content && m_content->items.valid(s.item) && m_content->items.info(s.item).isSplash()) {
            e.kind = SoundKind::PotionSplash; // a splash potion bursts where it vanishes
            raise(e);
            return;
        }
        if (t.stopped || glm::length(s.velocity) <= kArrowFlying)
            return;
        e.kind = SoundKind::ArrowHit;
        e.block = world::kAir;
        const vec3 dir = glm::normalize(s.velocity);
        for (const vec3 p : {s.position + dir * 0.3f, s.position}) {
            const world::BlockId b = block(world::voxelAt(p));
            if (b != world::kAir && b < m_registry->size() && !world::isPureFluid(m_registry->info(b))) {
                e.block = b;
                break;
            }
        }
        raise(e);
    }
}

void SoundTracker::localMove(u32 local, vec3 feet, vec3 velocity, bool onGround, f32 dt) {
    if (local >= m_local.size())
        return;
    Local& l = m_local[local];
    l.feet = feet;
    l.hasFeet = true;
    walk(l.walker, feet, velocity, onGround, dt, local, net::EntityKind::Player);
}

void SoundTracker::localSwings(u32 local, u32 count, vec3 at) {
    if (local >= m_local.size())
        return;
    Local& l = m_local[local];
    if (l.hasSwings && count != l.swings) {
        SoundEvent e;
        e.kind = SoundKind::Swing;
        e.position = at;
        e.local = local;
        raise(e);
    }
    l.swings = count;
    l.hasSwings = true;
}

void SoundTracker::localBow(u32 local, bool drawing, vec3 at) {
    if (local >= m_local.size())
        return;
    Local& l = m_local[local];
    if (drawing != l.drawing) {
        SoundEvent e;
        e.kind = drawing ? SoundKind::BowDraw : SoundKind::BowShoot;
        e.position = at;
        e.local = local;
        raise(e);
    }
    l.drawing = drawing;
}

void SoundTracker::localContainer(u32 local, const net::ContainerSnapshot* c) {
    if (local >= m_local.size())
        return;
    Local& l = m_local[local];
    const bool open = c != nullptr && c->kind != net::ContainerKind::None;
    if (open && (!l.containerOpen || c->voxel != l.containerVoxel)) {
        if (l.containerOpen)
            blockEvent(SoundKind::ContainerClose, l.containerVoxel, l.containerBlock, local);
        l.containerVoxel = c->voxel;
        l.containerBlock = block(c->voxel);
        blockEvent(SoundKind::ContainerOpen, l.containerVoxel, l.containerBlock, local);
    } else if (!open && l.containerOpen) {
        blockEvent(SoundKind::ContainerClose, l.containerVoxel, l.containerBlock, local);
    }
    l.containerOpen = open;
}

void SoundTracker::localInventory(u32 local, const net::InventorySnapshot* inv, const net::ContainerSnapshot* c,
                                  const items::Content* content, vec3 at) {
    if (local >= m_local.size())
        return;
    Local& l = m_local[local];
    if (!inv) {
        l.slots.clear();
        return;
    }
    if (content && !l.slots.empty()) {
        auto holds = [](const net::SlotState& s, const net::SlotState& tool) {
            return s.count > 0 && s.item == tool.item && (tool.instance == 0 || s.instance == tool.instance);
        };
        for (usize i = 0; i < l.slots.size(); ++i) {
            const net::SlotState& was = l.slots[i];
            if (was.count == 0 || !content->items.valid(was.item))
                continue;
            const u16 durability = content->items.info(was.item).durability;
            if (durability == 0 || was.wear + kToolBreakWear < durability)
                continue;
            if (i < inv->slots.size() && holds(inv->slots[i], was))
                continue;
            bool kept = false;
            for (const net::SlotState& s : inv->slots)
                kept = kept || holds(s, was);
            if (c)
                for (const net::SlotState& s : c->slots)
                    kept = kept || holds(s, was);
            if (kept)
                continue;
            SoundEvent e;
            e.kind = SoundKind::ToolBreak;
            e.position = at;
            e.local = local;
            raise(e);
        }
        // The offhand shield wore: it just stopped a hit (moving it away is silent).
        if (items::kOffhandSlot < l.slots.size() && items::kOffhandSlot < inv->slots.size()) {
            const net::SlotState& was = l.slots[items::kOffhandSlot];
            const net::SlotState& now = inv->slots[items::kOffhandSlot];
            const bool shield = was.count > 0 && content->items.valid(was.item) && content->items.info(was.item).isShield();
            if (shield && now.count > 0 && now.item == was.item && now.wear > was.wear) {
                SoundEvent e;
                e.kind = SoundKind::ShieldBlock;
                e.position = at;
                e.local = local;
                raise(e);
            }
        }
    }
    l.slots.assign(inv->slots.begin(), inv->slots.end());
}

void SoundTracker::update(f32 dt) {
    const f32 max2 = kIdleDistance * kIdleDistance;
    for (Tracked& t : m_entities) {
        if (!isCreature(t.state.kind) || t.state.health == 0)
            continue;
        bool near = false;
        for (const Local& l : m_local) {
            if (!l.hasFeet)
                continue;
            const vec3 d = t.state.position - l.feet;
            near = near || glm::dot(d, d) <= max2;
        }
        if (!near)
            continue;
        t.idle -= dt;
        if (t.idle > 0.0f)
            continue;
        ++t.idleCalls;
        t.idle += idleDelay(t.state.id, t.idleCalls);
        SoundEvent e;
        e.kind = SoundKind::CreatureIdle;
        e.position = t.state.position + vec3(0.0f, 0.5f, 0.0f);
        e.entity = t.state.kind;
        e.archetype = t.state.archetype;
        raise(e);
    }
}

} // namespace dc::client
