#pragma once
// The final boss fight (private to sim; dc/sim/boss.hpp says what it does).
// The boss is a creature in the CreatureSystem; this wakes it, adds its
// fireballs, summons and slams, resets it when the arena empties and records
// its defeat. Everything it needs from the Sim comes in through Hooks.
//
// Saved as <world>/boss.dcb:
//
//     dcboss 1
//     defeated 1

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "dc/creatures/system.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/boss.hpp"
#include "dc/sim/sim.hpp"

namespace dc::sim {

std::string encodeBossState(bool defeated);
std::optional<bool> decodeBossState(std::string_view text); // defeated, or nullopt when damaged

class BossSim {
public:
    struct Hooks {
        std::function<void(PlayerInfo&, u16, creatures::DamageCause)> damagePlayer;
        std::function<void(PlayerInfo&, vec3)> push;  // velocity change (m/s), like a creature's knockback
        // A raised shield facing `from` takes the hit (Alchemy::shieldStops); true = blocked.
        std::function<bool(PlayerInfo&, vec3 from, u16 amount)> shieldStops;
        std::function<net::EntityId()> allocateId;
        std::function<bool(ivec3)> solid;             // unloaded chunks count as solid
        std::function<void(std::string)> announce;    // a system chat line for everyone
    };

    BossSim(const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks, u64 seed);

    // Once per tick after combat (which drained this tick's deaths into `deaths`).
    void tick(std::span<PlayerInfo> players, std::span<const creatures::Death> deaths, f32 dt);
    void appendStates(std::vector<net::EntityState>& out) const;
    void appendProjectiles(std::vector<Sim::Projectile>& out) const;
    void drainDespawned(std::vector<net::EntityId>& out);

    BossStatus status() const;
    bool defeated() const { return m_defeated; }
    void setDefeated(bool defeated) { m_defeated = defeated; }

private:
    struct Fireball {
        net::EntityId id = net::kInvalidEntity;
        vec3 position{0.0f};
        vec3 velocity{0.0f};
        f32 travelled = 0.0f;
    };

    bool configured() const { return m_archetype != creatures::kNoArchetype && m_config.bossLair.has_value(); }
    bool inArena(const PlayerInfo& p, f32 radius) const;
    void wake();
    void sleep(); // despawn the boss and its minions; it comes back fresh
    void volley(vec3 from, const PlayerInfo& target);
    void summon(vec3 at);
    void slam(vec3 at, std::span<PlayerInfo> players);
    void stepFireballs(std::span<PlayerInfo> players, f32 dt);
    f32 rand01();

    const SimConfig& m_config;
    creatures::CreatureSystem& m_creatures;
    Hooks m_hooks;
    u64 m_rng;
    creatures::ArchetypeId m_archetype = creatures::kNoArchetype;
    creatures::ArchetypeId m_minion = creatures::kNoArchetype;
    items::ItemId m_fireballItem = items::kNoItem;
    bool m_defeated = false;
    bool m_enraged = false;
    net::EntityId m_boss = net::kInvalidEntity;
    u16 m_health = 0, m_maxHealth = 0;
    f32 m_volley = 0.0f, m_summon = 0.0f, m_slam = 0.0f, m_empty = 0.0f;
    std::vector<net::EntityId> m_minions;
    std::vector<Fireball> m_fireballs;
    std::vector<net::EntityId> m_despawned;
};

} // namespace dc::sim
