#include "dc/items/effects.hpp"

#include <algorithm>
#include <cmath>

namespace dc::items {
namespace {

struct EffectInfoRow {
    std::string_view name;
    std::string_view display;
    u32 color;
};

// Indexed by EffectType. Potion icon colours (tools/potions/make_potion_art.py)
// match these; no two potions share a hue family.
constexpr EffectInfoRow kRows[kEffectCount] = {
    {"none", "None", 0x385DC6},
    {"speed", "Speed", 0x4FCBEF},
    {"slowness", "Slowness", 0x4D5A78},
    {"haste", "Haste", 0xD9C043},
    {"mining_fatigue", "Mining fatigue", 0x4A4217},
    {"strength", "Strength", 0xE0A81E},
    {"weakness", "Weakness", 0x3F443F},
    {"regeneration", "Regeneration", 0xFF7EC4},
    {"poison", "Poison", 0x6B7F12},
    {"resistance", "Resistance", 0x8C6E52},
    {"fire_resistance", "Fire resistance", 0xF07028},
    {"water_breathing", "Water breathing", 0x1EB0A6},
    {"night_vision", "Night vision", 0x2B2BC4},
    {"invisibility", "Invisibility", 0xC4C6E0},
    {"jump_boost", "Jump boost", 0x7CE840},
    {"slow_falling", "Slow falling", 0xF6EAD0},
    {"instant_health", "Healing", 0xE62E2E},
    {"instant_damage", "Harming", 0x4A1236},
    {"hunger", "Hunger", 0x587653},
};

constexpr f32 kRegenSeconds = 2.5f;   // level I: one point every 50 ticks
constexpr f32 kPoisonSeconds = 1.25f; // level I: one point every 25 ticks
constexpr f32 kHungerExhaustPerSecond = 0.15f; // 0.005 per tick per level

f32 period(f32 base, u8 amplifier) {
    return base / static_cast<f32>(1u << std::min<u32>(amplifier, 5u));
}

u16 instantAmount(u32 base, u8 amplifier, f32 potency) {
    const f32 v = static_cast<f32>(base << std::min<u32>(amplifier, 3u)) * potency + 0.5f;
    return static_cast<u16>(std::clamp(v, 0.0f, 1000.0f));
}

} // namespace

std::string_view effectName(EffectType t) {
    const u32 i = static_cast<u32>(t);
    return i < kEffectCount ? kRows[i].name : kRows[0].name;
}

std::optional<EffectType> effectFromName(std::string_view name) {
    for (u32 i = 1; i < kEffectCount; ++i)
        if (kRows[i].name == name)
            return static_cast<EffectType>(i);
    return std::nullopt;
}

std::string effectDisplayName(EffectType t, u8 amplifier) {
    const u32 i = static_cast<u32>(t);
    std::string s(i < kEffectCount ? kRows[i].display : kRows[0].display);
    static constexpr std::string_view kRoman[] = {"", " II", " III", " IV", " V"};
    if (amplifier > 0)
        s += amplifier < 5 ? std::string(kRoman[amplifier]) : " " + std::to_string(amplifier + 1);
    return s;
}

u32 effectColor(EffectType t) {
    const u32 i = static_cast<u32>(t);
    return i < kEffectCount ? kRows[i].color : kRows[0].color;
}

u32 EffectState::mask() const {
    u32 m = 0;
    for (u32 i = 1; i < kEffectCount; ++i)
        if (effects[i].active())
            m |= 1u << i;
    return m;
}

EffectStep applyEffect(EffectState& state, const EffectGrant& grant, f32 potency, bool undead) {
    EffectStep step;
    const u32 i = static_cast<u32>(grant.type);
    if (grant.type == EffectType::None || i >= kEffectCount || potency <= 0.0f)
        return step;
    potency = std::min(potency, 1.0f);

    if (isInstant(grant.type)) {
        const bool heals = (grant.type == EffectType::InstantHealth) != undead;
        if (heals)
            step.heal = instantAmount(4, grant.amplifier, potency);
        else
            step.damage = instantAmount(6, grant.amplifier, potency);
        return step;
    }
    if (undead && (grant.type == EffectType::Regeneration || grant.type == EffectType::Poison))
        return step;

    const f32 seconds = grant.seconds * potency;
    if (seconds < 0.05f)
        return step;
    ActiveEffect& e = state.effects[i];
    if (!e.active() || grant.amplifier > e.amplifier) {
        e.amplifier = grant.amplifier;
        e.seconds = seconds;
        e.timer = 0.0f;
    } else if (grant.amplifier == e.amplifier) {
        e.seconds = std::max(e.seconds, seconds);
    }
    return step;
}

EffectStep stepEffects(EffectState& state, f32 dt, u16 health) {
    EffectStep step;
    for (u32 i = 1; i < kEffectCount; ++i) {
        ActiveEffect& e = state.effects[i];
        if (!e.active())
            continue;
        const f32 live = std::min(dt, e.seconds);
        switch (static_cast<EffectType>(i)) {
        case EffectType::Regeneration: {
            e.timer += live;
            const f32 p = period(kRegenSeconds, e.amplifier);
            while (e.timer >= p) {
                e.timer -= p;
                ++step.heal;
            }
            break;
        }
        case EffectType::Poison: {
            e.timer += live;
            const f32 p = period(kPoisonSeconds, e.amplifier);
            while (e.timer >= p) {
                e.timer -= p;
                if (health > step.damage + 1u)
                    ++step.damage;
            }
            break;
        }
        case EffectType::Hunger:
            step.exhaustion += kHungerExhaustPerSecond * static_cast<f32>(e.amplifier + 1u) * live;
            break;
        default:
            break;
        }
        e.seconds -= dt;
        if (e.seconds <= 0.0f)
            e = {};
    }
    return step;
}

void clearEffects(EffectState& state) { state = {}; }

f32 moveSpeedScale(const EffectState& state) {
    const f32 up = 1.0f + 0.2f * static_cast<f32>(state.level(EffectType::Speed));
    const f32 down = 1.0f - 0.15f * static_cast<f32>(state.level(EffectType::Slowness));
    return std::max(0.0f, up * down);
}

f32 jumpVelocityScale(const EffectState& state) {
    // Height grows with velocity squared: +50% height per level.
    return std::sqrt(1.0f + 0.5f * static_cast<f32>(state.level(EffectType::JumpBoost)));
}

f32 miningSpeedScale(const EffectState& state) {
    const f32 haste = 1.0f + 0.2f * static_cast<f32>(state.level(EffectType::Haste));
    const u32 fatigue = std::min(state.level(EffectType::MiningFatigue), 4u);
    return haste * std::pow(0.3f, static_cast<f32>(fatigue));
}

i32 meleeDamageBonus(const EffectState& state) {
    return 3 * static_cast<i32>(state.level(EffectType::Strength)) -
           4 * static_cast<i32>(state.level(EffectType::Weakness));
}

f32 damageTakenScale(const EffectState& state, bool fire) {
    if (fire && state.has(EffectType::FireResistance))
        return 0.0f;
    return std::max(0.0f, 1.0f - 0.2f * static_cast<f32>(state.level(EffectType::Resistance)));
}

} // namespace dc::items
