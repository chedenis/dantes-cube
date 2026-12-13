#pragma once
// Towns as villager settlements: adapts TownPass::townsNear to the creature
// system's SettlementSource, so villagers live in the generated towns.
//
//   auto towns = std::make_shared<game::TownPass>(blocks);
//   config.featurePasses.push_back(towns);
//   config.settlements = game::makeTownSettlements(towns, blocks, config.seed, config.generator);
//
// Set the seed and generator params first: the adapter keeps its own
// Generator with the same seed and params as the Sim's (towns only read the
// base terrain height), so it is pure and thread-safe like the pass itself.

#include <memory>

#include "dc/creatures/settlement.hpp"
#include "towns.hpp"

namespace dc::game {

creatures::PoiKind toCreaturePoi(PoiKind kind);
creatures::Settlement toSettlement(const TownInfo& town);

std::shared_ptr<const creatures::SettlementSource> makeTownSettlements(std::shared_ptr<const TownPass> towns,
                                                                       const world::BlockRegistry& registry,
                                                                       worldgen::Seed seed,
                                                                       const worldgen::GeneratorParams& params);

} // namespace dc::game
