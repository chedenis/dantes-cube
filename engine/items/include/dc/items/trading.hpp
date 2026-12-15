#pragma once
// Trading with townsfolk (frozen interface). Villagers buy and sell for jade.
// A villager's profession comes from the workstation block by its home (a
// furnace makes a smith, a hay bale a farmer); professions and their offers
// are data in the content file's [profession <name>] sections:
//
//   [profession farmer]
//   title = Farmer
//   workstation = hay_bale
//   offer = 20 wheat -> 1 jade
//   offer = 1 jade -> 4 apple uses 16
//   offer = 3 jade + 1 stick -> 1 iron_hoe uses 3
//
// Each offer sells out after `uses` trades (default kDefaultTradeUses) until
// the villager restocks. A profession with no workstation is the fallback for
// villagers who have none nearby. Pure rules; the sim keeps one TraderState
// per villager.

#include <span>
#include <string>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/item.hpp"
#include "dc/world/block.hpp"

namespace dc::items {

struct Content;

using ProfessionId = u16;
inline constexpr ProfessionId kNoProfession = 0xFFFF;
inline constexpr u8 kDefaultTradeUses = 12;

struct TradeOffer {
    ItemStack cost;   // what the player pays
    ItemStack cost2;  // a second price (empty = none)
    ItemStack result; // what the player gets
    u8 maxUses = kDefaultTradeUses;
};

struct Profession {
    std::string name;  // "farmer"
    std::string title; // shown on the trade screen, "Farmer"
    std::vector<world::BlockId> workstations; // family blocks; empty = the fallback profession
    std::vector<TradeOffer> offers;
};

struct TraderState {
    ProfessionId profession = kNoProfession;
    std::vector<u8> uses; // per offer, trades since the last restock
    f32 sinceRestock = 0.0f; // seconds since the first sale after the last restock
};

// The profession whose workstation is `block` (any variant), or kNoProfession.
ProfessionId professionForWorkstation(const Content& content, world::BlockId block);
// The first profession without a workstation, or kNoProfession.
ProfessionId fallbackProfession(const Content& content);
// A fresh, fully stocked trader of that profession.
TraderState makeTrader(const Content& content, ProfessionId profession);

// Whether `inventory` holds the offer's whole price.
bool canAfford(const Inventory& inventory, const TradeOffer& offer);
// Trades once: takes the price, gives the result, counts a use. False (and
// nothing changes) when the offer does not exist, is sold out, the price is
// missing or the result would not fit once the price is paid.
bool trade(const Content& content, Inventory& inventory, TraderState& trader, u16 offer);
// Refills every offer.
void restock(TraderState& trader);
// Advances the restock clock by dt. The clock runs only while some offer has
// been used since the last restock; after `restockSeconds` of it every offer
// is refilled (returns true).
bool tickTrader(TraderState& trader, f32 dt, f32 restockSeconds);

} // namespace dc::items
