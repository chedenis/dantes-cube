// Trading with townsfolk (workstream K): wire format, trade rules, villagers.

#include <gtest/gtest.h>

#include "dc/net/protocol.hpp"

using namespace dc;

TEST(Trading, TraderSnapshotOnTheWire) {
    net::ServerUpdate u;
    net::ContainerSnapshot c;
    c.player = 2;
    c.kind = net::ContainerKind::Trader;
    c.entity = 77;
    c.profession = 3;
    net::TradeOfferState o;
    o.cost = {10, 20, 0, 0};
    o.cost2 = {11, 1, 0, 0};
    o.result = {12, 1, 0, 0};
    o.uses = 4;
    o.maxUses = 12;
    c.offers = {o, net::TradeOfferState{}};
    u.containers = {c};
    const auto back = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(back);
    EXPECT_EQ(std::get<net::ServerUpdate>(*back).containers, u.containers);
}

TEST(Trading, TradeRequestsOnTheWire) {
    net::ClientCommands cmds;
    net::PlayerCommand open;
    open.player = 1;
    open.inventory.op = net::InventoryOp::OpenTrade;
    open.inventory.entity = 4242;
    net::PlayerCommand buy;
    buy.player = 1;
    buy.sequence = 1;
    buy.inventory.op = net::InventoryOp::Trade;
    buy.inventory.recipe = 5;
    buy.inventory.times = 3;
    buy.inventory.entity = 99; // not sent with Trade
    cmds.commands = {open, buy};
    const auto back = net::decodeMessage(net::encodeMessage(cmds));
    ASSERT_TRUE(back);
    const auto& got = std::get<net::ClientCommands>(*back).commands;
    ASSERT_EQ(got.size(), 2u);
    EXPECT_EQ(got[0].inventory.op, net::InventoryOp::OpenTrade);
    EXPECT_EQ(got[0].inventory.entity, 4242u);
    EXPECT_EQ(got[1].inventory.op, net::InventoryOp::Trade);
    EXPECT_EQ(got[1].inventory.recipe, 5);
    EXPECT_EQ(got[1].inventory.times, 3);
    EXPECT_EQ(got[1].inventory.entity, net::kInvalidEntity);
}

// ---- Content and rules ---------------------------------------------------------

#include <memory>

#include "blocks.hpp"
#include "dc/items/content.hpp"
#include "dc/items/trading.hpp"
#include "dc/sim/sim.hpp"
#include "item_content.hpp"

namespace {

struct Game {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);

    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    items::ItemStack stack(const char* name, u16 n) const { return {item(name), n, 0, 0}; }
    items::ProfessionId profession(std::string_view name) const {
        for (usize i = 0; i < content->professions.size(); ++i)
            if (content->professions[i].name == name)
                return static_cast<items::ProfessionId>(i);
        return items::kNoProfession;
    }
    // Index of the offer of `prof` that gives `result`.
    u16 offerFor(items::ProfessionId prof, const char* result) const {
        const auto& offers = content->professions[prof].offers;
        for (usize i = 0; i < offers.size(); ++i)
            if (offers[i].result.item == item(result))
                return static_cast<u16>(i);
        return 0xFFFF;
    }
};

} // namespace

TEST(TradingContent, ProfessionsTradeInJade) {
    Game g;
    const items::Content& c = *g.content;
    ASSERT_GE(c.professions.size(), 4u);
    const items::ItemId jade = g.item("jade");
    ASSERT_NE(jade, items::kNoItem);
    for (const items::Profession& p : c.professions) {
        EXPECT_FALSE(p.title.empty()) << p.name;
        EXPECT_GE(p.offers.size(), 4u) << p.name;
        bool buys = false, sells = false;
        for (const items::TradeOffer& o : p.offers) {
            EXPECT_TRUE(o.cost.item == jade || o.result.item == jade) << p.name << ": every trade is paid in jade";
            EXPECT_GT(o.maxUses, 0) << p.name;
            buys |= o.result.item == jade;
            sells |= o.cost.item == jade;
        }
        EXPECT_TRUE(buys && sells) << p.name << " both buys (for jade) and sells (for jade)";
    }
    const items::ProfessionId farmer = g.profession("farmer"), smith = g.profession("smith"),
                              carpenter = g.profession("carpenter"), peddler = g.profession("peddler");
    ASSERT_NE(farmer, items::kNoProfession);
    ASSERT_NE(smith, items::kNoProfession);
    ASSERT_NE(carpenter, items::kNoProfession);
    ASSERT_NE(peddler, items::kNoProfession);
    EXPECT_EQ(items::professionForWorkstation(c, *g.r.find("hay_bale")), farmer);
    EXPECT_EQ(items::professionForWorkstation(c, g.b.crafting.furnace), smith);
    EXPECT_EQ(items::professionForWorkstation(c, g.b.crafting.workbench), carpenter);
    EXPECT_EQ(items::professionForWorkstation(c, *g.r.find("stone")), items::kNoProfession);
    EXPECT_EQ(items::fallbackProfession(c), peddler);
    EXPECT_EQ(c.professions[farmer].title, "Farmer");
}

TEST(TradingContent, OfferSyntax) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    items::Content c;
    const auto res = items::loadContent(R"(
[item jade]
[item gem]
[profession seller]
title = Gem Seller
workstation = stone
offer = 2 jade -> 1 gem
offer = 3 jade + 1 gem -> 2 gem uses 3
offer = 1 jade -> 1 mystery_box
)",
                                        r, c);
    EXPECT_TRUE(res.ok());
    EXPECT_EQ(res.warnings.size(), 1u); // mystery_box: skipped
    ASSERT_EQ(c.professions.size(), 1u);
    const items::Profession& p = c.professions[0];
    EXPECT_EQ(p.title, "Gem Seller");
    ASSERT_EQ(p.offers.size(), 2u);
    EXPECT_EQ(p.offers[0].cost.count, 2);
    EXPECT_TRUE(p.offers[0].cost2.empty());
    EXPECT_EQ(p.offers[0].maxUses, items::kDefaultTradeUses);
    EXPECT_EQ(p.offers[1].cost2.item, *c.items.find("gem"));
    EXPECT_EQ(p.offers[1].result.count, 2);
    EXPECT_EQ(p.offers[1].maxUses, 3);
    EXPECT_EQ(items::professionForWorkstation(c, *r.find("stone")), 0);
    EXPECT_EQ(items::fallbackProfession(c), items::kNoProfession);

    items::Content bad;
    EXPECT_FALSE(items::loadContent("[item jade]\n[profession x]\noffer = 2 jade\n", r, bad).ok());
    EXPECT_FALSE(items::loadContent("[item jade]\n[profession x]\noffer = 2 jade -> 1 jade enchant mend\n", r, bad).ok());
    EXPECT_FALSE(items::loadContent("[item jade]\n[profession x]\noffer = 2 jade -> 1 jade enchant wish 1\n", r, bad).ok());
    EXPECT_FALSE(items::loadContent("[item jade]\n[profession x]\noffer = 2 jade -> 1 jade enchant mend 2\n", r, bad).ok());
    EXPECT_FALSE(items::loadContent("[item jade]\n[profession x]\noffer = 2 jade -> 1 jade uses 0\n", r, bad).ok());
    EXPECT_FALSE(items::loadContent("[item jade]\n[profession x]\nprice = 2\n", r, bad).ok());
}

TEST(TradingRules, TradeTakesThePriceAndGivesTheGoods) {
    Game g;
    const items::Content& c = *g.content;
    const items::ProfessionId smith = g.profession("smith");
    items::TraderState t = items::makeTrader(c, smith);
    ASSERT_EQ(t.uses.size(), c.professions[smith].offers.size());
    const u16 pick = g.offerFor(smith, "iron_pickaxe");
    ASSERT_NE(pick, 0xFFFF);
    const items::TradeOffer& o = c.professions[smith].offers[pick];

    items::Inventory inv;
    inv.add(c.items, g.stack("jade", static_cast<u16>(o.cost.count - 1)));
    EXPECT_FALSE(items::canAfford(inv, o));
    EXPECT_FALSE(items::trade(c, inv, t, pick));
    inv.add(c.items, g.stack("jade", 30));
    const u32 before = inv.count(g.item("jade"));
    EXPECT_TRUE(items::trade(c, inv, t, pick));
    EXPECT_EQ(inv.count(g.item("jade")), before - o.cost.count);
    EXPECT_EQ(inv.count(g.item("iron_pickaxe")), 1u);
    EXPECT_EQ(t.uses[pick], 1);

    // Sold out after maxUses until restocked.
    while (items::trade(c, inv, t, pick)) {
    }
    EXPECT_EQ(t.uses[pick], o.maxUses);
    EXPECT_FALSE(items::trade(c, inv, t, pick));
    EXPECT_FALSE(items::trade(c, inv, t, 0xFFFE)); // no such offer

    // The restock clock starts with the first sale.
    EXPECT_FALSE(items::tickTrader(t, 599.0f, 600.0f));
    EXPECT_TRUE(items::tickTrader(t, 2.0f, 600.0f));
    EXPECT_EQ(t.uses[pick], 0);
    EXPECT_FALSE(items::tickTrader(t, 1000.0f, 600.0f)); // nothing sold: nothing to restock
    EXPECT_EQ(t.sinceRestock, 0.0f);
}

TEST(TradingRules, NoRoomForTheGoodsMeansNoTrade) {
    Game g;
    const items::Content& c = *g.content;
    const items::ProfessionId smith = g.profession("smith");
    items::TraderState t = items::makeTrader(c, smith);
    const u16 pick = g.offerFor(smith, "iron_pickaxe");
    items::Inventory inv;
    for (u32 i = 0; i < items::kInventorySlots; ++i)
        inv.setSlot(i, g.stack("dirt", 64));
    inv.setSlot(0, g.stack("jade", 64)); // a full stack: paying never frees the slot
    const items::Inventory before = inv;
    EXPECT_FALSE(items::trade(c, inv, t, pick));
    EXPECT_EQ(inv, before);
    EXPECT_EQ(t.uses[pick], 0);
}

// ---- The server ----------------------------------------------------------------

namespace {

struct TradeSim {
    Game g;
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = 0;
    u32 seq = 0;
    vec3 feet{0.0f};

    TradeSim() {
        sim::SimConfig c;
        c.checkBreakTime = false;
        c.viewRadiusChunks = 2;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.spawnCreatures = false;
        c.content = g.content;
        c.tradeRestockSeconds = 5.0f;
        sim = std::make_unique<sim::Sim>(g.r, c);
        p = sim->addPlayer("Dante");
        for (int i = 0; i < 20; ++i)
            send();
        feet = sim->player(p)->move.position;
    }
    sim::TickResult send(net::EditRequest edit = {}, net::InventoryRequest inv = {}, u8 slot = 0) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.edit = edit;
        c.inventory = inv;
        c.selectedSlot = slot;
        return sim->tick(std::span(&c, 1));
    }
    const items::Inventory& inv() const { return sim->player(p)->inventory; }
    u8 slotOf(const char* name) const {
        for (u8 i = 0; i < items::kInventorySlots; ++i)
            if (inv().slot(i).item == g.item(name))
                return i;
        return 255;
    }
    void place(const char* block, ivec3 at) {
        sim->give(p, g.stack(block, 1));
        send();
        ASSERT_EQ(send({net::EditKind::Place, at - ivec3(0, 1, 0), {0, 1, 0}, *g.r.find(block)}, {}, slotOf(block))
                      .edits.size(),
                  1u);
    }
    net::EntityId spawnVillager(vec3 at) {
        const auto id = sim->creatureSystem().catalog().find("villager");
        return sim->creatureSystem().spawn(*id, at);
    }
    static net::InventoryRequest open(net::EntityId e) {
        net::InventoryRequest r;
        r.op = net::InventoryOp::OpenTrade;
        r.entity = e;
        return r;
    }
    static net::InventoryRequest buy(u16 offer, u8 times = 1) {
        net::InventoryRequest r;
        r.op = net::InventoryOp::Trade;
        r.recipe = offer;
        r.times = times;
        return r;
    }
};

} // namespace

TEST(TradingSim, VillagerByAFurnaceIsASmith) {
    TradeSim s;
    const ivec3 base(static_cast<i32>(std::floor(s.feet.x)), static_cast<i32>(std::floor(s.feet.y)),
                     static_cast<i32>(std::floor(s.feet.z)));
    s.place("furnace", base + ivec3(3, 0, 0));
    const net::EntityId v = s.spawnVillager(s.feet + vec3(2.0f, 0.0f, 0.0f));
    ASSERT_NE(v, net::kInvalidEntity);

    sim::TickResult r = s.send({}, TradeSim::open(v));
    ASSERT_EQ(r.containers.size(), 1u);
    const net::ContainerSnapshot& c = r.containers[0];
    EXPECT_EQ(c.kind, net::ContainerKind::Trader);
    EXPECT_EQ(c.entity, v);
    const items::ProfessionId smith = s.g.profession("smith");
    EXPECT_EQ(c.profession, smith);
    ASSERT_EQ(c.offers.size(), s.g.content->professions[smith].offers.size());
    ASSERT_NE(s.sim->trader(v), nullptr);

    // Sell coal for jade, three times over.
    const u16 coal = 0;
    ASSERT_EQ(c.offers[coal].cost.item, s.g.item("coal"));
    s.sim->give(s.p, s.g.stack("coal", 50));
    r = s.send({}, TradeSim::buy(coal, 5));
    EXPECT_EQ(s.inv().count(s.g.item("jade")), 3u);
    EXPECT_EQ(s.inv().count(s.g.item("coal")), 5u);
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].offers[coal].uses, 3);

    // Restocks a while after the sale (5 s in this test).
    for (int i = 0; i < 6 * 30; ++i)
        s.send();
    EXPECT_EQ(s.sim->trader(v)->uses[coal], 0);

    // Closing the screen stops trading.
    net::InventoryRequest close;
    close.op = net::InventoryOp::CloseContainer;
    r = s.send({}, close);
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].kind, net::ContainerKind::None);
    s.send({}, TradeSim::buy(coal));
    EXPECT_EQ(s.inv().count(s.g.item("coal")), 5u);
}

TEST(TradingSim, OnlyVillagersInReachTrade) {
    TradeSim s;
    // Nobody there, then a villager too far away, then a chicken.
    EXPECT_TRUE(s.send({}, TradeSim::open(12345)).containers.empty());
    const net::EntityId far = s.spawnVillager(s.feet + vec3(15.0f, 0.0f, 0.0f));
    EXPECT_TRUE(s.send({}, TradeSim::open(far)).containers.empty());
    const auto chicken = s.sim->creatureSystem().catalog().find("chicken");
    const net::EntityId hen = s.sim->creatureSystem().spawn(*chicken, s.feet + vec3(1.5f, 0.0f, 0.0f));
    EXPECT_TRUE(s.send({}, TradeSim::open(hen)).containers.empty());

    // A villager with no workstation nearby is a peddler.
    const net::EntityId near = s.spawnVillager(s.feet + vec3(1.5f, 0.0f, 1.5f));
    const sim::TickResult r = s.send({}, TradeSim::open(near));
    ASSERT_EQ(r.containers.size(), 1u);
    EXPECT_EQ(r.containers[0].profession, s.g.profession("peddler"));

    // The villager going away closes it.
    s.sim->creatureSystem().despawn(near);
    bool closed = false;
    for (int i = 0; i < 5 && !closed; ++i)
        for (const net::ContainerSnapshot& c : s.send().containers)
            closed |= c.kind == net::ContainerKind::None;
    EXPECT_TRUE(closed);
}

// ---- Towns: workstations and beds ------------------------------------------------

#include "templates.hpp"

TEST(TradingTowns, HousesHaveBedsAndShopsHaveCounters) {
    using namespace game::towns;
    // Houses: a bed and a door; the trades live in the shops now.
    for (u64 seed = 0; seed < 100; ++seed) {
        HouseSpec spec;
        spec.seed = seed * 0x9E3779B97F4A7C15ull;
        const Template t = buildHouse(spec);
        for (const Cell& c : t.structure.cells)
            EXPECT_FALSE(c.role == Role::Furnace || c.role == Role::Hay || c.role == Role::Bookshelf)
                << "no workstation at home";
        bool bed = false, door = false;
        for (const TemplatePoi& p : t.pois) {
            bed |= p.kind == game::PoiKind::Bed;
            door |= p.kind == game::PoiKind::Door;
        }
        EXPECT_TRUE(bed && door);
    }
    // Shops: the workstation at the back, the shopkeeper's spot, the counter,
    // the customer's spot in front of it, and a sign naming the trade.
    for (Role trade : {Role::Hay, Role::Furnace, Role::Workbench, Role::Campfire, Role::Bookshelf,
                       Role::BrewingStand, Role::CartographyTable}) {
        const Template t = buildShop(trade, 7);
        ivec3 shop{0}, counter{0};
        u32 shops = 0, counters = 0;
        for (const TemplatePoi& p : t.pois) {
            if (p.kind == game::PoiKind::Shop) {
                shop = p.pos;
                ++shops;
            } else if (p.kind == game::PoiKind::Counter) {
                counter = p.pos;
                ++counters;
            }
        }
        ASSERT_EQ(shops, 1u);
        ASSERT_EQ(counters, 1u);
        const Structure& st = t.structure;
        auto roleAt = [&](ivec3 tc) { return st.at(tc + st.anchor).role; };
        EXPECT_EQ(roleAt(shop - ivec3(0, 0, 1)), trade) << "workstation right behind the shopkeeper";
        EXPECT_EQ(roleAt(shop + ivec3(0, 0, 1)), Role::Crate) << "the counter in front of them";
        EXPECT_EQ(counter, shop + ivec3(0, 0, 2));
        EXPECT_TRUE(t.hasSign);
        EXPECT_EQ(t.signTitle, shopTitle(trade));
    }
}

TEST(TradingTowns, TownsHaveSignedShopsAndShopkeepersWorkThere) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    const worldgen::Generator gen(r, worldgen::Seed{0xDA17E5C0BEull});
    const auto towns = std::make_shared<game::TownPass>(r);
    const auto home = towns->townInCell(gen, {0, 0});
    ASSERT_TRUE(home);
    u32 shops = 0, counters = 0, shopSigns = 0;
    for (const game::TownPoi& p : home->pois) {
        shops += p.kind == game::PoiKind::Shop;
        counters += p.kind == game::PoiKind::Counter;
    }
    for (const game::TownSign& s : home->signs)
        shopSigns += s.lines[1] != "Welcome to";
    EXPECT_GE(shops, 3u);
    EXPECT_EQ(counters, shops);
    EXPECT_EQ(shopSigns, shops);
}

// ---- Librarian: enchanted books (Mend only comes from here) -------------------

#include "dc/items/enchant.hpp"

TEST(TradingContent, LibrarianSellsEnchantedBooksIncludingMend) {
    Game g;
    const items::Content& c = *g.content;
    const items::ProfessionId librarian = g.profession("librarian");
    ASSERT_NE(librarian, items::kNoProfession);
    EXPECT_EQ(items::professionForWorkstation(c, *g.r.find("bookshelf")), librarian);
    const items::ItemId book = g.item("enchanted_book");
    ASSERT_NE(book, items::kNoItem);
    u16 mend = 0xFFFF;
    const auto& offers = c.professions[librarian].offers;
    for (u16 i = 0; i < offers.size(); ++i)
        if (offers[i].result.item == book && items::enchantLevel(offers[i].result, items::EnchantId::Mend) == 1)
            mend = i;
    ASSERT_NE(mend, 0xFFFF) << "a Mend book is for sale";
    // Nobody else sells Mend.
    for (const items::Profession& p : c.professions) {
        if (p.name == "librarian")
            continue;
        for (const items::TradeOffer& o : p.offers)
            EXPECT_EQ(items::enchantLevel(o.result, items::EnchantId::Mend), 0) << p.name;
    }

    // Buying it gives an enchanted book carrying Mend.
    items::TraderState t = items::makeTrader(c, librarian);
    items::Inventory inv;
    inv.add(c.items, g.stack("jade", 20));
    inv.add(c.items, g.stack("book", 2));
    ASSERT_TRUE(items::trade(c, inv, t, mend));
    bool got = false;
    for (u32 i = 0; i < items::kInventorySlots; ++i)
        got |= inv.slot(i).item == book && items::enchantLevel(inv.slot(i), items::EnchantId::Mend) == 1;
    EXPECT_TRUE(got);
    EXPECT_EQ(inv.count(g.item("book")), 1u);
}

TEST(TradingContent, AlchemistSellsPotionsAtABrewingStand) {
    Game g;
    const items::Content& c = *g.content;
    const items::ProfessionId alchemist = g.profession("alchemist");
    ASSERT_NE(alchemist, items::kNoProfession);
    EXPECT_EQ(items::professionForWorkstation(c, *g.r.find("brewing_stand")), alchemist);
    EXPECT_EQ(c.professions[alchemist].offers.size(), 9u) << "no offer skipped for a missing item";
    EXPECT_NE(g.offerFor(alchemist, "healing_potion"), 0xFFFF);
}

TEST(TradingContent, CartographerSellsMapsAtACartographyTable) {
    Game g;
    const items::Content& c = *g.content;
    const items::ProfessionId cartographer = g.profession("cartographer");
    ASSERT_NE(cartographer, items::kNoProfession);
    EXPECT_EQ(items::professionForWorkstation(c, g.b.trading.cartographyTable), cartographer);
    EXPECT_EQ(c.professions[cartographer].offers.size(), 7u) << "no offer skipped for a missing item";
    EXPECT_NE(g.offerFor(cartographer, "map"), 0xFFFF);
    EXPECT_NE(g.offerFor(cartographer, "compass"), 0xFFFF);
}
