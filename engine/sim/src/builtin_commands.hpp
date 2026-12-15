#pragma once
// Built-in chat commands (see dc/sim/commands.hpp), registered by Sim::Sim.
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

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
// Game modes, advancements and statistics (workstream Q2): /gamemode,
// /advancement, /stats.
void registerProgressCommands(Sim& sim, CommandRegistry& registry);

// Player selectors: a name, @s (yourself), @p (nearest player), @a (everyone),
// @r (someone at random). Empty when nothing matches.
std::vector<net::PlayerId> resolveTargets(const Sim& sim, net::PlayerId sender, std::string_view word);
// "Ann, Bob" or "5 players".
std::string targetNames(const Sim& sim, std::span<const net::PlayerId> ids);

} // namespace dc::sim
