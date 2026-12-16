#pragma once
// The final boss at the bottom of hell (workstream M, Phase 4): a lair that a
// generation pass carves at the bottom of the last circle of hell, and the
// fight the Sim runs there. The boss is an ordinary hostile creature from the
// catalog (it walks, chases and hits like any monster, and players hurt it with
// any weapon); the Sim adds what a creature cannot do on its own:
//
//   * It sleeps until a player comes within wakeRadius of the lair centre,
//     then wakes (announced in chat) and fights.
//   * Every volleySeconds it throws volleySize fireballs, fanned, at the
//     nearest player in the arena: they fly straight (no gravity), burst on
//     blocks without breaking them and hurt the first player they touch.
//   * Below enrageAt of its health it is enraged: volleys come faster
//     (enragedVolleySeconds), every summonSeconds it calls summonCount minions
//     (up to maxMinions alive), and every slamSeconds it slams the ground,
//     hurting and throwing back every player within slamRadius.
//   * With no player in the arena for resetSeconds it goes back to sleep at
//     full health (it is despawned and made again; its minions go too).
//   * Killed, it is defeated for good: announced in chat, remembered in the
//     save (<world>/boss.dcb) and never made again. Its loot is the content's
//     [loot <creature>] table, like any creature a player kills.
//
// Bosses are off in Peaceful (like every monster) but come back when the
// difficulty does.

#include <string>

#include "dc/core/types.hpp"
#include "dc/net/protocol.hpp"

namespace dc::sim {

// Where the boss lives: the arena's floor centre (the boss stands on it) and
// its radius in metres (XZ). Players inside the radius, within `height`
// metres above the floor (and 4 below), are "in the arena".
struct BossLair {
    ivec3 centre{0};
    f32 radius = 32.0f;
    f32 height = 24.0f;
};

struct BossParams {
    std::string creature = "hollow_king";  // archetype name; no such archetype = no boss
    std::string minion = "ash_imp";        // archetype name it summons
    std::string fireballItem = "fireball"; // item a fireball shows as (EntityKind::Projectile)
    f32 wakeRadius = 24.0f;
    f32 resetSeconds = 30.0f;
    f32 enrageAt = 0.5f;                   // share of max health
    // Fireballs.
    f32 volleySeconds = 6.0f;
    f32 enragedVolleySeconds = 4.0f;
    u32 volleySize = 3;
    f32 volleySpread = 0.18f;              // radians between fireballs in a volley
    f32 fireballSpeed = 14.0f;             // m/s
    f32 fireballRange = 48.0f;             // metres before it burns out
    u16 fireballDamage = 4;               // was 5 (eased after the blind playtest, 2026-12-16)
    // Enraged.
    f32 summonSeconds = 20.0f;
    u32 summonCount = 2;                   // was 3
    u32 maxMinions = 4;                    // was 6: the enraged imp swarm overwhelmed full hellfire
    f32 slamSeconds = 8.0f;
    f32 slamRadius = 5.0f;
    u16 slamDamage = 6;
    f32 slamPush = 10.0f;                  // m/s, outward and up
};

// What the fight looks like now (tests, debug views, HUD).
struct BossStatus {
    bool configured = false;  // SimConfig::bossLair set and the archetype exists
    bool defeated = false;
    bool awake = false;
    bool enraged = false;
    net::EntityId entity = net::kInvalidEntity; // the live boss, if any
    u16 health = 0;
    u16 maxHealth = 0;
    u32 minions = 0;          // its summoned minions still alive
    u32 fireballs = 0;        // its fireballs in flight
};

} // namespace dc::sim
