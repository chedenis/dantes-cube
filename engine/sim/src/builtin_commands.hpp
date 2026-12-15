#pragma once
// Built-in chat commands (see dc/sim/commands.hpp), registered by Sim::Sim.
#include <functional>

#include "dc/items/item.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/commands.hpp"

namespace dc::sim {

// Sim internals the commands need beyond the public Sim API.
struct BuiltinHooks {
    std::function<void(net::PlayerId)> kill;
    // Removes every item (or only `only`, unless kNoItem); returns how many.
    std::function<u32(net::PlayerId, items::ItemId only)> clear;
    std::function<f32(net::PlayerId)> yaw; // radians, the player's latest look
};

void registerBuiltinCommands(Sim& sim, CommandRegistry& registry, BuiltinHooks hooks);

} // namespace dc::sim
