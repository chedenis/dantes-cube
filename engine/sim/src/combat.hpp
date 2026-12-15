#pragma once
// Server-side combat (private to sim): melee swings, bows and arrows, and
// creature loot. The Sim calls into it for each player command and once per
// tick; everything it needs from the Sim (player damage, dropped items,
// inventory replication) comes in through Hooks.
//
//   * Melee: while PlayerCommand::attack is held and the swing is ready, the
//     player hits what the held weapon reaches. Swords, clubs and fists hit the
//     one target under the crosshair (a slightly fattened box, so fast
//     monsters are not frustrating); axes cleave every target in their arc.
//     Blocks in between stop the blow; villagers are never hit.
//   * Bows: PlayerCommand::use held draws (needs ammo); letting go fires an
//     arrow whose speed, damage and knockback grow with the draw.
//   * Arrows fly under gravity, hit creature boxes (and players with pvp),
//     stick in blocks for a while and are replicated as EntityKind::Projectile.

#include <functional>
#include <vector>

#include "dc/creatures/system.hpp"
#include "dc/items/content.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/world.hpp"

namespace dc::sim {

class Combat {
public:
    struct Hooks {
        std::function<void(PlayerInfo&, u16, creatures::DamageCause)> damagePlayer;
        std::function<void(vec3 at, vec3 velocity, items::ItemStack, f32 pickupDelaySeconds)> spawnDropped;
        std::function<void(net::PlayerId)> inventoryChanged;
        std::function<net::EntityId()> allocateId;
        std::function<bool(ivec3)> solid; // unloaded chunks count as solid
        // A player's raised shield stops a blow from `from` (true = no damage, no knockback).
        std::function<bool(PlayerInfo&, vec3 from, u16 amount, bool axe)> shieldStops;
        std::function<void(vec3 at, u32 points)> dropXp; // experience orbs (kills)
        // Statistics (workstream Q2): damage_dealt, mob_kills, killed.<creature>, player_kills.
        std::function<void(net::PlayerId, std::string_view key, u64 amount)> stat;
    };

    Combat(const world::World& world, const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks,
           u64 seed);

    // One player command (after movement). yaw is the command's look yaw.
    void command(PlayerInfo& p, std::span<PlayerInfo> everyone, f32 yaw, const net::PlayerCommand& c, f32 dt);
    // Once per tick, after the creatures moved: arrows, timers, deaths and loot.
    void tick(std::span<PlayerInfo> players, net::Tick now, f32 dt);
    // Projectile states for replication, and ids that went away.
    void appendStates(std::vector<net::EntityState>& out) const;
    void drainDespawned(std::vector<net::EntityId>& out);

    // Player anim byte (net::kAnimSwingMask counter | kAnimDrawingBow).
    u8 animOf(net::PlayerId player) const;
    void forget(net::PlayerId player);

    std::vector<Sim::Projectile> projectiles() const;
    // Creatures that died during the last tick() (the boss fight checks for its boss).
    std::span<const creatures::Death> deaths() const { return m_deaths; }

    // Look direction from yaw (0 = -Z) and pitch (up positive).
    static vec3 lookDir(f32 yaw, f32 pitch);
    // Entry distance of a ray into an axis-aligned box, or < 0 when it misses.
    static f32 rayBox(vec3 origin, vec3 dir, vec3 lo, vec3 hi);

private:
    struct Arrow {
        Sim::Projectile p;
        f32 yaw = 0.0f, pitch = 0.0f;
        f32 knockback = 0.0f;
        f32 age = 0.0f;   // seconds in flight
        f32 stuckFor = 0.0f;
    };
    struct PerPlayer {
        net::PlayerId id = net::kInvalidPlayer;
        u8 swings = 0;
        bool usePrev = false;
    };

    PerPlayer& per(net::PlayerId id);
    const items::ItemDesc* heldDesc(const PlayerInfo& p) const;
    bool swing(PlayerInfo& p, std::span<PlayerInfo> everyone, f32 yaw, const items::WeaponStats& w);
    void fire(PlayerInfo& p, f32 yaw, const items::WeaponStats& w, f32 draw);
    void stepArrow(Arrow& a, std::span<PlayerInfo> players, f32 dt, bool& remove);
    bool blockedBetween(vec3 from, vec3 to) const;
    u16 roll(u16 lo, u16 hi);
    void wear(PlayerInfo& p); // one use of the held weapon's durability

    const world::World& m_world;
    const SimConfig& m_config;
    creatures::CreatureSystem& m_creatures;
    Hooks m_hooks;
    u64 m_rng;
    std::vector<Arrow> m_arrows;
    std::vector<PerPlayer> m_players;
    std::vector<net::EntityId> m_despawned;
    std::vector<creatures::Target> m_targets; // scratch
    std::vector<creatures::Death> m_deaths;   // scratch
};

} // namespace dc::sim
