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
