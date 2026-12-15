#pragma once
// Server-side status effects, potions and shields (private to sim; workstream L).
//
//   * Effects (dc/items/effects.hpp) live on players (PlayerInfo::effects) and
//     on creatures (here, by entity). Every tick they count down; regeneration
//     heals, poison hurts, hunger tires; the rest change movement (through
//     world::MoveState scales, so client prediction agrees), mining speed,
//     melee damage, damage taken, breathing and fire.
//   * Drinks: holding use with a drinkable item drinks it after
//     DrinkStats::seconds; the bottle comes back. A glass bottle used while
//     looking at water fills. Splash potions are thrown when use is pressed,
//     fly like arrows and break on the first block, creature or player,
//     reaching everyone within SimConfig::splashRadius (weaker further out).
//   * Shields: in the offhand slot (or held), raised while use is held with
//     nothing else to use. Raised for ShieldStats::raiseSeconds, a shield stops
//     every hit from in front (creatures, melee, arrows), wears by the damage
//     it took, slows the player, and an axe-class blow knocks it down for a while.
//
// The Sim calls into it like Combat; what it needs from the Sim comes in
// through Hooks.

#include <functional>
#include <span>
#include <unordered_map>
#include <vector>

#include "dc/creatures/system.hpp"
#include "dc/items/content.hpp"
#include "dc/items/effects.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/world.hpp"

namespace dc::sim {

class Alchemy {
public:
    struct Hooks {
        std::function<void(PlayerInfo&, u16, creatures::DamageCause)> damagePlayer;
        std::function<void(vec3 at, vec3 velocity, items::ItemStack, f32 pickupDelaySeconds)> spawnDropped;
        std::function<void(net::PlayerId)> inventoryChanged;
        std::function<net::EntityId()> allocateId;
        std::function<bool(ivec3)> solid;          // unloaded chunks count as solid
        std::function<world::Fluid(ivec3)> fluid;
    };

    Alchemy(const SimConfig& config, creatures::CreatureSystem& creatures, Hooks hooks, u64 seed);

    // Before a command's movement step: speed, jump and slow-fall from effects
    // and a raised shield, into the player's MoveState.
    void prepareMove(PlayerInfo& p) const;
    // After the command: drinking, throwing, filling bottles, raising the shield.
    void command(PlayerInfo& p, f32 yaw, const net::PlayerCommand& c, f32 dt);
    // Once per tick: effects on players and creatures, splash potions in flight, shield timers.
    void tick(std::span<PlayerInfo> players, f32 dt);

    // Incoming player damage after resistance and fire resistance (fractions carried).
    u16 filterDamage(PlayerInfo& p, u16 amount, creatures::DamageCause cause);
    // Whether `p`'s raised shield stops a blow coming from `from` (the shield
    // wears; an axe blow knocks it down). True = the hit is cancelled.
    bool shieldStops(PlayerInfo& p, vec3 from, u16 amount, bool axe);
    // Same for a creature's attack: the nearest monster within reach is the attacker.
    bool shieldStopsCreature(PlayerInfo& p, u16 amount);
    // Effects an eaten or drunk item gives (each rolls its chance).
    void applyItemEffects(PlayerInfo& p, const items::ItemDesc& d);

    // Any entity: a player (found in `players`) or a creature.
    bool applyEffect(std::span<PlayerInfo> players, net::EntityId target, const items::EffectGrant& g,
                     f32 potency = 1.0f, net::PlayerId source = net::kInvalidPlayer);
    const items::EffectState* effectsOf(std::span<const PlayerInfo> players, net::EntityId target) const;
    void clear(std::span<PlayerInfo> players, net::EntityId target);

    // Fills in effects, shield and blocking on replicated states, and adds splash potions in flight.
    void decorate(std::span<const PlayerInfo> players, std::vector<net::EntityState>& entities) const;
    void appendStates(std::vector<net::EntityState>& out) const;
    void drainDespawned(std::vector<net::EntityId>& out);
    // Effects snapshots for players whose effects changed (or who never got one).
    void effectUpdates(std::span<const PlayerInfo> players, std::vector<net::EffectsSnapshot>& out);

    bool blocking(const PlayerInfo& p) const;
    // The shield the player would raise (offhand first, then the held item), or kNoItem.
    items::ItemId shieldOf(const PlayerInfo& p) const;
    void forget(net::PlayerId player);

    // Splash potions in flight (tests).
    struct Splash {
        net::EntityId entity = net::kInvalidEntity;
        vec3 position{0.0f};
        vec3 velocity{0.0f};
        net::PlayerId owner = net::kInvalidPlayer;
        items::ItemId item = items::kNoItem;
        f32 age = 0.0f;
    };
    const std::vector<Splash>& splashes() const { return m_splashes; }

    static bool isUndead(std::string_view archetype);

private:
    struct PerPlayer {
        net::PlayerId id = net::kInvalidPlayer;
        items::ItemId drinking = items::kNoItem;
        f32 drinkSeconds = 0.0f;
        bool usePrev = false;
        f32 yaw = 0.0f;           // latest command's look yaw (shield facing)
        f32 damageCarry = 0.0f;
        net::EffectsSnapshot sent;
        bool everSent = false;
    };
    struct CreatureEffects {
        items::EffectState state;
        net::PlayerId source = net::kInvalidPlayer;
    };

    PerPlayer& per(net::PlayerId id);
    const items::ItemDesc* heldDesc(const PlayerInfo& p) const;
    void finishDrink(PlayerInfo& p, const items::ItemDesc& d);
    void throwSplash(PlayerInfo& p, f32 yaw, items::ItemId item);
    bool fillBottle(PlayerInfo& p, f32 yaw);
    void stepSplash(Splash& s, std::span<PlayerInfo> players, f32 dt, bool& remove);
    void burst(const Splash& s, vec3 at, std::span<PlayerInfo> players, net::EntityId directCreature,
               const PlayerInfo* directPlayer);
    void applyToPlayer(PlayerInfo& p, const items::EffectGrant& g, f32 potency);
    void applyToCreature(net::EntityId id, const items::EffectGrant& g, f32 potency, net::PlayerId source);
    f32 roll();
    void consumeHeld(PlayerInfo& p, items::ItemId leftover);

    const SimConfig& m_config;
    creatures::CreatureSystem& m_creatures;
    Hooks m_hooks;
    u64 m_rng;
    items::ItemId m_glassBottle = items::kNoItem;
    items::ItemId m_waterBottle = items::kNoItem;
    std::vector<PerPlayer> m_players;
    std::unordered_map<net::EntityId, CreatureEffects> m_creatureEffects;
    std::vector<Splash> m_splashes;
    std::vector<net::EntityId> m_despawned;
    std::vector<creatures::Target> m_targets; // scratch
};

} // namespace dc::sim
