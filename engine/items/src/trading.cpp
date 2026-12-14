#include "dc/items/trading.hpp"

#include "dc/items/content.hpp"

namespace dc::items {

// TODO(K): stubs until the trading implementation lands.
ProfessionId professionForWorkstation(const Content&, world::BlockId) { return kNoProfession; }
ProfessionId fallbackProfession(const Content&) { return kNoProfession; }
TraderState makeTrader(const Content&, ProfessionId profession) {
    TraderState t;
    t.profession = profession;
    return t;
}
bool canAfford(const Inventory&, const TradeOffer&) { return false; }
bool trade(const Content&, Inventory&, TraderState&, u16) { return false; }
void restock(TraderState& trader) {
    for (u8& u : trader.uses)
        u = 0;
    trader.sinceRestock = 0.0f;
}
bool tickTrader(TraderState&, f32, f32) { return false; }

} // namespace dc::items
