#pragma once
// Hunger: a food bar of 20 beside the hearts (Minecraft's rules, our food).
//
// Everything tiring adds exhaustion (sprinting, jumping, swimming, mining,
// fighting, getting hurt, healing). Every 4 exhaustion takes one point of
// saturation, or one point of food once saturation is gone. Eating raises
// both (FoodStats in dc/items/item.hpp). A full bar with saturation left
// heals fast (a heart every 0.5 s of play while it lasts), 18 or more heals
// slowly (every 4 s), and an empty bar starves the player every 4 s down to
// HungerRules::starveFloor health. Sprinting needs more than 6 food.
//
// Pure data plus rules, like Inventory: the sim owns a HungerState per
// player, replicates the food bar in EntityState and saves it with the
// player (players.dcp: "food <points> <saturation> <exhaustion>").

#include "dc/core/types.hpp"
#include "dc/items/item.hpp"

namespace dc::items {

inline constexpr u8 kMaxFood = 20;
inline constexpr f32 kExhaustionPerPoint = 4.0f;
inline constexpr f32 kStartSaturation = 5.0f; // new players and respawns
inline constexpr u8 kSprintMinFood = 7;       // sprinting needs more than 6 food

// Exhaustion costs (Minecraft's values).
inline constexpr f32 kExhaustSprintPerMetre = 0.1f;
inline constexpr f32 kExhaustSwimPerMetre = 0.01f;
inline constexpr f32 kExhaustJump = 0.05f;
inline constexpr f32 kExhaustSprintJump = 0.2f;
inline constexpr f32 kExhaustBreakBlock = 0.005f;
inline constexpr f32 kExhaustAttack = 0.1f;
inline constexpr f32 kExhaustHurt = 0.1f;
inline constexpr f32 kExhaustHeal = 6.0f; // per health point healed by a full bar

struct HungerState {
    u8 food = kMaxFood;
    f32 saturation = kStartSaturation; // 0..food
    f32 exhaustion = 0.0f;             // 0..kExhaustionPerPoint
    f32 timer = 0.0f;                  // seconds towards the next heal or starve
    bool operator==(const HungerState&) const = default;
};

// Tunables (difficulty levels will set these).
struct HungerRules {
    f32 fastHealSeconds = 0.5f; // full bar with saturation left
    f32 healSeconds = 4.0f;     // food >= healMinFood
    u8 healMinFood = 18;
    f32 starveSeconds = 4.0f;   // food 0
    u16 starveFloor = 1;        // starving never takes health below this (0 = can starve to death)
};

// What one stepHunger() did to health.
struct HungerStep {
    u16 heal = 0;   // health points to add
    u16 starve = 0; // health points of starvation damage
};

// Adds exhaustion and turns every full kExhaustionPerPoint into a point of
// saturation (or food when saturation is gone).
void addExhaustion(HungerState& hunger, f32 amount);

// Advances `dt` seconds: heals when fed and hurt, starves when empty.
// Healing adds its own exhaustion.
HungerStep stepHunger(HungerState& hunger, u16 health, u16 maxHealth, f32 dt, const HungerRules& rules = {});

// Whether `food` can be eaten now (not food, or a full bar, says no unless
// the food is always edible).
bool canEat(const HungerState& hunger, const FoodStats& food);

// Applies one eaten item.
void eat(HungerState& hunger, const FoodStats& food);

inline bool canSprint(u8 food) { return food >= kSprintMinFood; }

} // namespace dc::items
