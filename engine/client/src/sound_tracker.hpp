#pragma once
// Sound events (private to dc::client): turns what the client sees each frame
// into SoundEvents for the game to play. Pure bookkeeping, no audio and no
// world ownership; blocks are read through a lookup function so tests can
// feed a tiny fake world.
//
// Inputs:
//  * observe(update): every server update, after the world applied it.
//    Remote players' movement, swing counters and bow bits; every entity's
//    health; items, creatures and arrows that disappear.
//  * localMove / localSwings / localBow / localContainer / localInventory:
//    each local player's predicted state once per frame.
//  * update(dt): creature idle timers.
//  * raise / raiseLater: events the client knows directly (break, place, dig
//    tick, drop).
//
// Rules (distances in metres, speeds in m/s):
//  * Footstep: players on the ground and not in a fluid, one per kStrideMetres
//    of horizontal travel (the first after half a stride). Jumps over 2 m of
//    horizontal travel in one update (teleports, respawns) are ignored.
//  * Land: on touching the ground after falling more than kLandFall below the
//    highest point of the airborne stretch, or with a downward speed above
//    kLandSpeed (more than a plain jump's 8 m/s). A softer landing after at
//    least kLandStepAir seconds in the air gives one Footstep instead.
//  * Splash: the feet+0.5 voxel turns fluid while the player was airborne or
//    falling faster than 2 m/s. Swim: every kSwimSeconds while in a fluid and
//    moving faster than 0.5 m/s.
//  * Swing: a local player's predicted swing count changes, or a remote
//    player's replicated swing counter (anim & 0x7F) changes.
//  * BowDraw / BowShoot: local prediction for local players, anim bit 7
//    turning on / off for remote players.
//  * Health (first sighting is the baseline; rises are ignored):
//    - players: drop to > 0 = PlayerHurt, to 0 = PlayerDeath (local = the
//      local index when it is one of ours).
//    - creatures, monsters, npcs: drop to > 0 = CreatureHurt, to 0 =
//      CreatureDeath; disappearing with last health 0 and no death raised
//      yet = CreatureDeath. Any drop also raises MeleeHit at the entity when
//      a player (local or remote) stands within kMeleeReach of it (ranged
//      hits have ArrowHit instead); local = nearest local player in reach.
//  * CreatureIdle: per living creature a timer of 8..20 s drawn from a hash
//    of (entity id, call number), counting down only while a local player is
//    within kIdleDistance.
//  * ArrowHit: a projectile that was flying (> 2 m/s) slows below 0.5 m/s or
//    disappears in flight. block = the solid block just ahead along its last
//    velocity or at its position, air when none (hit an entity).
//  * ItemPickup: an item entity despawns within kPickupDistance of a local
//    player's body centre; local = nearest.
//  * ContainerOpen / ContainerClose: container(local) null -> set -> null;
//    block and position = the container voxel (block remembered from open).
//  * ToolBreak: a slot that held an item with durability, at most
//    kToolBreakWear uses from breaking, no longer holds it and the same item
//    (instance, or item id for instance 0) is nowhere in the new inventory or
//    open container.
//
// No per-frame heap growth after warm-up: entity and event storage are
// vectors that are cleared and reused.

#include <functional>
#include <span>
#include <vector>

#include "dc/client/client.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/world/block.hpp"

namespace dc::client {

class SoundTracker {
public:
    static constexpr f32 kStrideMetres = 1.6f;
    static constexpr f32 kLandFall = 1.5f;
    static constexpr f32 kLandSpeed = 9.0f;
    static constexpr f32 kLandStepAir = 0.15f;
    static constexpr f32 kSwimSeconds = 0.8f;
    static constexpr f32 kDigTickSeconds = 0.25f;
    static constexpr f32 kMeleeReach = 4.5f;
    static constexpr f32 kIdleDistance = 16.0f;
    static constexpr f32 kIdleMinSeconds = 8.0f;
    static constexpr f32 kIdleMaxSeconds = 20.0f;
    static constexpr f32 kPickupDistance = 2.5f;
    static constexpr u32 kToolBreakWear = 2;

    using BlockLookup = std::function<world::BlockId(ivec3)>;

    SoundTracker(const world::BlockRegistry& registry, BlockLookup lookup);

    // Clears last frame's events; queued raiseLater() events move in.
    void beginFrame();
    std::span<const SoundEvent> events() const { return m_events; }

    void setLocalPlayers(std::span<const net::PlayerId> ids);
    void setTickSeconds(f32 seconds) { m_tickSeconds = seconds; }
    // Items (splash potions burst with PotionSplash); may stay null.
    void setContent(const items::Content* content) { m_content = content; }

    // A server update, after the client world applied it. Stale updates
    // (older than the newest seen) are ignored.
    void observe(const net::ServerUpdate& update);

    // Local player `local`'s predicted feet, velocity and ground contact this frame.
    void localMove(u32 local, vec3 feet, vec3 velocity, bool onGround, f32 dt);
    // Predicted swing count (CombatView::localSwings) and bow state; `at` = the eye.
    void localSwings(u32 local, u32 count, vec3 at);
    void localBow(u32 local, bool drawing, vec3 at);
    // container(local) this frame (null when none is open).
    void localContainer(u32 local, const net::ContainerSnapshot* container);
    // inventory(local) this frame; content may be null (no tool wear then).
    void localInventory(u32 local, const net::InventorySnapshot* inventory, const net::ContainerSnapshot* container,
                        const items::Content* content, vec3 at);

    // Creature idle timers (needs localMove first for the distance check).
    void update(f32 dt);

    void raise(const SoundEvent& e) { m_events.push_back(e); }
    // Kept for the next beginFrame() (calls made between frames).
    void raiseLater(const SoundEvent& e) { m_pending.push_back(e); }
    // Helpers for block sounds at a voxel's centre.
    void blockEvent(SoundKind kind, ivec3 voxel, world::BlockId block, u32 local);

    // The block a walker at `feet` stands on (air when none).
    world::BlockId groundBlock(vec3 feet) const;
    // Seconds until creature `id`'s `call`-th idle sound (deterministic).
    static f32 idleDelay(net::EntityId id, u32 call);

    usize trackedEntities() const { return m_entities.size(); }

private:
    struct Walker {
        bool has = false;
        vec3 last{0.0f};
        bool onGround = true;
        bool inFluid = false;
        f32 stride = kStrideMetres * 0.5f; // metres left to the next step
        f32 swim = 0.0f;
        f32 peakY = 0.0f;
        f32 minVy = 0.0f;
        f32 airTime = 0.0f;
    };
    struct Tracked {
        net::EntityState state;
        net::Tick tick = 0;
        Walker walker;
        f32 idle = 0.0f;
        u32 idleCalls = 0;
        bool dead = false;     // death raised
        bool stopped = false;  // projectile landed
    };
    struct Local {
        net::PlayerId id = net::kInvalidPlayer;
        Walker walker;
        bool hasFeet = false;
        vec3 feet{0.0f};
        u32 swings = 0;
        bool hasSwings = false;
        bool drawing = false;
        bool containerOpen = false;
        ivec3 containerVoxel{0};
        world::BlockId containerBlock = world::kAir;
        std::vector<net::SlotState> slots; // last inventory seen
    };
    const items::Content* m_content = nullptr;

    void walk(Walker& w, vec3 feet, vec3 velocity, bool onGround, f32 dt, u32 local, net::EntityKind kind);
    void seen(Tracked& t, const net::EntityState& now, f32 dt);
    void vanished(const Tracked& t);
    u32 localIndex(net::PlayerId owner) const;
    u32 nearestLocal(vec3 at, f32 maxDistance) const;
    bool playerNear(vec3 at, f32 maxDistance) const;
    world::BlockId block(ivec3 v) const { return m_lookup ? m_lookup(v) : world::kAir; }
    world::Fluid fluidAt(vec3 p) const;

    const world::BlockRegistry* m_registry;
    BlockLookup m_lookup;
    std::vector<SoundEvent> m_events;
    std::vector<SoundEvent> m_pending;
    std::vector<Tracked> m_entities; // sorted by id
    std::vector<Local> m_local;
    net::Tick m_lastTick = 0;
    f32 m_tickSeconds = 1.0f / 30.0f;
};

} // namespace dc::client
