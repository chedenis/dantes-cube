#include "settlements.hpp"

namespace dc::game {
namespace {

class TownSettlements final : public creatures::SettlementSource {
public:
    TownSettlements(std::shared_ptr<const TownPass> towns, const world::BlockRegistry& registry, worldgen::Seed seed,
                    const worldgen::GeneratorParams& params)
        : m_towns(std::move(towns)), m_generator(registry, seed, params) {}

    std::vector<creatures::Settlement> settlementsNear(ivec2 xz, i32 radius) const override {
        std::vector<creatures::Settlement> out;
        for (const TownInfo& t : m_towns->townsNear(m_generator, xz, radius))
            out.push_back(toSettlement(t));
        return out;
    }

private:
    std::shared_ptr<const TownPass> m_towns;
    worldgen::Generator m_generator;
};

} // namespace

creatures::PoiKind toCreaturePoi(PoiKind kind) {
    switch (kind) {
    case PoiKind::Well: return creatures::PoiKind::Well;
    case PoiKind::Market: return creatures::PoiKind::Market;
    case PoiKind::Door: return creatures::PoiKind::Door;
    case PoiKind::Church: return creatures::PoiKind::Church;
    case PoiKind::Bench: return creatures::PoiKind::Bench;
    case PoiKind::Lantern: return creatures::PoiKind::Lantern;
    case PoiKind::Bed: return creatures::PoiKind::Bed;
    case PoiKind::Shop: return creatures::PoiKind::Market; // the shopkeeper's spot behind the counter
    case PoiKind::Counter: return creatures::PoiKind::Other; // the customer's side
    }
    return creatures::PoiKind::Other;
}

creatures::Settlement toSettlement(const TownInfo& town) {
    creatures::Settlement s;
    s.centre = town.centre;
    s.radius = town.radius;
    s.pois.reserve(town.pois.size());
    for (const TownPoi& p : town.pois)
        s.pois.push_back({p.pos, toCreaturePoi(p.kind)});
    return s;
}

std::shared_ptr<const creatures::SettlementSource> makeTownSettlements(std::shared_ptr<const TownPass> towns,
                                                                       const world::BlockRegistry& registry,
                                                                       worldgen::Seed seed,
                                                                       const worldgen::GeneratorParams& params) {
    if (!towns)
        return nullptr;
    return std::make_shared<TownSettlements>(std::move(towns), registry, seed, params);
}

} // namespace dc::game
