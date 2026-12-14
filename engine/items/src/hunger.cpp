#include "dc/items/hunger.hpp"

namespace dc::items {

// TODO(WSD): hunger rules.
void addExhaustion(HungerState& hunger, f32 amount) {
    (void)hunger;
    (void)amount;
}

HungerStep stepHunger(HungerState& hunger, u16 health, u16 maxHealth, f32 dt, const HungerRules& rules) {
    (void)hunger;
    (void)health;
    (void)maxHealth;
    (void)dt;
    (void)rules;
    return {};
}

bool canEat(const HungerState& hunger, const FoodStats& food) {
    (void)hunger;
    (void)food;
    return false;
}

void eat(HungerState& hunger, const FoodStats& food) {
    (void)hunger;
    (void)food;
}

} // namespace dc::items
