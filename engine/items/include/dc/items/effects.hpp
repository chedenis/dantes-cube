#pragma once
// Status effects (potions, some foods, monster attacks): timed buffs and
// debuffs on players and creatures, Minecraft's rules with our own potions.
//
// Each effect has a level (amplifier 0 = level I) and seconds left. Applying
// an effect the target already has keeps the stronger one; at the same level
// the longer time wins. Instant effects (healing, harming) act once and are
// never stored. Regeneration heals one point every 2.5 s >> amplifier,
// poison hurts one point every 1.25 s >> amplifier but never below 1 health,
// hunger (food poisoning) adds exhaustion. The rest change other rules:
// movement and jump (world::MoveState), mining speed, melee damage, damage
// taken, breathing, fire, falling, night vision and invisibility.
//
// Pure data plus rules, like HungerState: the sim owns an EffectState per
// player and per affected creature, replicates which effects are active in
// net::EntityState::effects (every client), sends their levels and times to
// the owner (net::EffectsSnapshot), and saves players' effects
// (players.dcp: "effect <name> <amplifier> <seconds>").

#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "dc/core/types.hpp"

namespace dc::items {

// Append-only: the numbers go on the wire (bits of net::EntityState::effects).
enum class EffectType : u8 {
    None = 0,
    Speed,          // +20% move speed per level
    Slowness,       // -15% move speed per level
    Haste,          // +20% mining speed per level
    MiningFatigue,  // x0.3 mining speed per level
    Strength,       // +3 melee damage per level
    Weakness,       // -4 melee damage per level
    Regeneration,   // heals over time
    Poison,         // hurts over time, never below 1 health
    Resistance,     // -20% damage taken per level
    FireResistance, // no damage from fire and lava
    WaterBreathing, // breath never runs out
    NightVision,    // the view is lit as if by day
    Invisibility,   // others do not see the avatar; monsters notice from closer
    JumpBoost,      // +50% jump height per level
    SlowFalling,    // falls slowly, no fall damage
    InstantHealth,  // instant: heals 4 << amplifier
    InstantDamage,  // instant: hurts 6 << amplifier
    Hunger,         // food poisoning: extra exhaustion
    Count
};
inline constexpr u32 kEffectCount = static_cast<u32>(EffectType::Count);
static_assert(kEffectCount <= 32, "effect bits must fit net::EntityState::effects");

constexpr u32 effectBit(EffectType t) { return 1u << static_cast<u32>(t); }
constexpr bool isInstant(EffectType t) { return t == EffectType::InstantHealth || t == EffectType::InstantDamage; }
// Debuffs (red in the HUD; splash potions of these are thrown at monsters).
constexpr bool isHarmful(EffectType t) {
    return t == EffectType::Slowness || t == EffectType::MiningFatigue || t == EffectType::Weakness ||
           t == EffectType::Poison || t == EffectType::InstantDamage || t == EffectType::Hunger;
}

// Content-file name ("speed", "fire_resistance", ...) and back.
std::string_view effectName(EffectType t);
std::optional<EffectType> effectFromName(std::string_view name);
// Display name with level ("Speed II").
std::string effectDisplayName(EffectType t, u8 amplifier);
// Potion liquid and particle colour, 0xRRGGBB.
u32 effectColor(EffectType t);

// What an item (potion, food) or an attack gives: content files write
// "effect = speed 0 180" (name, amplifier, seconds) and "effect = hunger 0 30 30%".
struct EffectGrant {
    EffectType type = EffectType::None;
    u8 amplifier = 0;    // 0 = level I
    f32 seconds = 0.0f;  // 0 for instant effects
    f32 chance = 1.0f;   // 0..1 (foods)
    bool operator==(const EffectGrant&) const = default;
};

struct ActiveEffect {
    u8 amplifier = 0;
    f32 seconds = 0.0f; // left; 0 = not active
    f32 timer = 0.0f;   // towards the next regeneration / poison tick
    bool active() const { return seconds > 0.0f; }
    bool operator==(const ActiveEffect&) const = default;
};

struct EffectState {
    std::array<ActiveEffect, kEffectCount> effects{};

    const ActiveEffect& get(EffectType t) const { return effects[static_cast<u32>(t)]; }
    bool has(EffectType t) const { return get(t).active(); }
    // 0 when inactive, otherwise amplifier + 1.
    u32 level(EffectType t) const { return has(t) ? get(t).amplifier + 1u : 0u; }
    // Bits (effectBit) of the active effects.
    u32 mask() const;
    bool any() const { return mask() != 0; }
    bool operator==(const EffectState&) const = default;
};

// What applying or stepping effects did to health and hunger.
struct EffectStep {
    u16 heal = 0;
    u16 damage = 0;
    f32 exhaustion = 0.0f;
};

// Applies `grant` scaled by `potency` (0..1: a splash potion's falloff with
// distance scales durations and instant amounts). Undead (bone knights,
// shades) take harm from healing and heal from harming, and ignore
// regeneration and poison. The chance is not rolled here.
EffectStep applyEffect(EffectState& state, const EffectGrant& grant, f32 potency = 1.0f, bool undead = false);

// Advances `dt` seconds: counts every effect down and ticks regeneration,
// poison and hunger. `health` is the target's health now (poison stops at 1).
EffectStep stepEffects(EffectState& state, f32 dt, u16 health);

// Removes every effect (drinking milk, dying).
void clearEffects(EffectState& state);

// ---- What the effects change -------------------------------------------------

// Move speed multiplier (speed and slowness), never below 0.
f32 moveSpeedScale(const EffectState& state);
// Jump velocity multiplier (jump boost).
f32 jumpVelocityScale(const EffectState& state);
// Mining speed multiplier (haste and mining fatigue): divide break time by it.
f32 miningSpeedScale(const EffectState& state);
// Melee damage added (strength) or taken away (weakness); a hit never drops below 0.
i32 meleeDamageBonus(const EffectState& state);
// Fraction of incoming damage kept: resistance; fire resistance makes fire
// and lava 0 (`fire` says whether the damage is fire or lava).
f32 damageTakenScale(const EffectState& state, bool fire);

} // namespace dc::items
