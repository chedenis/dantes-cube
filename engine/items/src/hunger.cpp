#include "dc/items/hunger.hpp"

#include <algorithm>

namespace dc::items {

void addExhaustion(HungerState& h, f32 amount) {
    if (amount <= 0.0f)
        return;
    h.exhaustion += amount;
    while (h.exhaustion >= kExhaustionPerPoint) {
        h.exhaustion -= kExhaustionPerPoint;
        if (h.saturation > 0.0f)
            h.saturation = std::max(0.0f, h.saturation - 1.0f);
        else if (h.food > 0)
            --h.food;
    }
}

HungerStep stepHunger(HungerState& h, u16 health, u16 maxHealth, f32 dt, const HungerRules& rules) {
    HungerStep out;
    const bool hurt = health < maxHealth;
    f32 period = 0.0f;
    enum class Mode { None, Heal, Starve } mode = Mode::None;
    if (h.food >= kMaxFood && h.saturation > 0.0f && hurt) {
        mode = Mode::Heal;
        period = rules.fastHealSeconds;
    } else if (h.food >= rules.healMinFood && hurt) {
        mode = Mode::Heal;
        period = rules.healSeconds;
    } else if (h.food == 0 && health > rules.starveFloor) {
        mode = Mode::Starve;
        period = rules.starveSeconds;
    }
    if (mode == Mode::None || period <= 0.0f) {
        h.timer = 0.0f;
        return out;
    }
    h.timer += dt;
    // Small slack: a sum of 1/30 s steps lands a hair under the period.
    while (h.timer + 1e-4f >= period) {
        h.timer -= period;
        if (mode == Mode::Heal) {
            if (health + out.heal >= maxHealth)
                break;
            ++out.heal;
            addExhaustion(h, kExhaustHeal);
        } else {
            if (health - out.starve <= rules.starveFloor)
                break;
            ++out.starve;
        }
    }
    h.timer = std::max(h.timer, 0.0f);
    return out;
}

bool canEat(const HungerState& h, const FoodStats& food) {
    if (food.points == 0)
        return false;
    return food.alwaysEdible || h.food < kMaxFood;
}

void eat(HungerState& h, const FoodStats& food) {
    h.food = static_cast<u8>(std::min<u32>(kMaxFood, u32{h.food} + food.points));
    h.saturation = std::min(static_cast<f32>(h.food),
                            h.saturation + static_cast<f32>(food.points) * food.saturation * 2.0f);
}

} // namespace dc::items
