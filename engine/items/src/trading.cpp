#include "dc/items/trading.hpp"

#include "dc/items/content.hpp"

namespace dc::items {

ProfessionId professionForWorkstation(const Content& content, world::BlockId block) {
    const world::BlockId family = content.familyOf(block);
    for (usize i = 0; i < content.professions.size(); ++i)
        for (world::BlockId w : content.professions[i].workstations)
            if (w == family)
                return static_cast<ProfessionId>(i);
    return kNoProfession;
}

ProfessionId fallbackProfession(const Content& content) {
    for (usize i = 0; i < content.professions.size(); ++i)
        if (content.professions[i].workstations.empty())
            return static_cast<ProfessionId>(i);
    return kNoProfession;
}

TraderState makeTrader(const Content& content, ProfessionId profession) {
    TraderState t;
    t.profession = profession;
    if (profession < content.professions.size())
        t.uses.assign(content.professions[profession].offers.size(), 0);
    return t;
}

bool canAfford(const Inventory& inventory, const TradeOffer& offer) {
    if (offer.cost.empty())
        return false;
    u32 need = offer.cost.count;
    if (!offer.cost2.empty()) {
        if (offer.cost2.item == offer.cost.item)
            need += offer.cost2.count;
        else if (inventory.count(offer.cost2.item) < offer.cost2.count)
            return false;
    }
    return inventory.count(offer.cost.item) >= need;
}

bool trade(const Content& content, Inventory& inventory, TraderState& trader, u16 offer) {
    if (trader.profession >= content.professions.size())
        return false;
    const Profession& p = content.professions[trader.profession];
    if (offer >= p.offers.size())
        return false;
    if (trader.uses.size() != p.offers.size())
        trader.uses.resize(p.offers.size(), 0);
    const TradeOffer& o = p.offers[offer];
    if (trader.uses[offer] >= o.maxUses || o.result.empty() || !canAfford(inventory, o))
        return false;
    Inventory after = inventory;
    if (!after.remove(o.cost.item, o.cost.count))
        return false;
    if (!o.cost2.empty() && !after.remove(o.cost2.item, o.cost2.count))
        return false;
    if (after.add(content.items, o.result) > 0)
        return false; // no room for the goods
    inventory = after;
    ++trader.uses[offer];
    return true;
}

void restock(TraderState& trader) {
    for (u8& u : trader.uses)
        u = 0;
    trader.sinceRestock = 0.0f;
}

bool tickTrader(TraderState& trader, f32 dt, f32 restockSeconds) {
    bool used = false;
    for (u8 u : trader.uses)
        used |= u > 0;
    if (!used) {
        trader.sinceRestock = 0.0f; // the clock starts with the first sale
        return false;
    }
    trader.sinceRestock += dt;
    if (trader.sinceRestock < restockSeconds)
        return false;
    restock(trader);
    return true;
}

} // namespace dc::items
