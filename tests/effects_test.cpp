// Status effects, brewing stands, shields in the offhand slot, and their
// content-file keys and wire form (workstream L).

#include "dc/items/brewing.hpp"
#include "dc/items/content.hpp"
#include "dc/items/effects.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/player_save.hpp"
#include "dc/net/protocol.hpp"

#include <gtest/gtest.h>

using namespace dc;
using namespace dc::items;

namespace {

struct Blocks {
    world::BlockRegistry r;
    world::CoreBlocks core = world::registerCoreBlocks(r);
    world::BlockId stand = r.add(world::BlockDesc::uniform("brewing_stand", "stone"));
};

constexpr const char* kPotions = R"(
[item glass_bottle]
[item water_bottle]
drink = 1.6
empty = glass_bottle
[item brimstone_dust]
[item glowberry]
[item murky_potion]
drink = 1.6
empty = glass_bottle
[item night_vision_potion]
kind = consumable
max_stack = 1
drink = 1.6
empty = glass_bottle
effect = night_vision 0 180
[item splash_healing_potion]
kind = consumable
max_stack = 1
splash = true
effect = instant_health 1
[item raw_chicken]
effect = hunger 0 30 30%
[item shield]
kind = shield
durability = 336
shield = 0.25 180 5

[brew]
water_bottle + brimstone_dust = murky_potion
murky_potion + glowberry = night_vision_potion

[brewing]
stand = brewing_stand
fuel = brimstone_dust 20
)";

Content load(const Blocks& b) {
    Content c;
    const ContentLoadResult r = loadContent(kPotions, b.r, c);
    EXPECT_TRUE(r.ok()) << (r.errors.empty() ? "" : r.errors.front());
    EXPECT_TRUE(r.warnings.empty()) << (r.warnings.empty() ? "" : r.warnings.front());
    return c;
}

ItemId id(const Content& c, std::string_view name) { return c.items.find(name).value(); }

} // namespace

TEST(Effects, NamesRoundTripAndBitsFit) {
    for (u32 i = 1; i < kEffectCount; ++i) {
        const auto t = static_cast<EffectType>(i);
        EXPECT_EQ(effectFromName(effectName(t)), t) << i;
        EXPECT_NE(effectBit(t), 0u);
    }
    EXPECT_FALSE(effectFromName("none"));
    EXPECT_EQ(effectDisplayName(EffectType::Speed, 1), "Speed II");
    EXPECT_EQ(effectDisplayName(EffectType::FireResistance, 0), "Fire resistance");
}

TEST(Effects, StrongerWinsSameLevelKeepsTheLongerTime) {
    EffectState s;
    applyEffect(s, {EffectType::Speed, 0, 60.0f});
    applyEffect(s, {EffectType::Speed, 0, 30.0f});
    EXPECT_FLOAT_EQ(s.get(EffectType::Speed).seconds, 60.0f);
    applyEffect(s, {EffectType::Speed, 1, 10.0f});
    EXPECT_EQ(s.level(EffectType::Speed), 2u);
    EXPECT_FLOAT_EQ(s.get(EffectType::Speed).seconds, 10.0f);
    applyEffect(s, {EffectType::Speed, 0, 500.0f}); // weaker: ignored
    EXPECT_EQ(s.level(EffectType::Speed), 2u);
    EXPECT_EQ(s.mask(), effectBit(EffectType::Speed));
}

TEST(Effects, InstantEffectsActOnceAndSwapForUndead) {
    EffectState s;
    EXPECT_EQ(applyEffect(s, {EffectType::InstantHealth, 0}).heal, 4u);
    EXPECT_EQ(applyEffect(s, {EffectType::InstantHealth, 1}).heal, 8u);
    EXPECT_EQ(applyEffect(s, {EffectType::InstantDamage, 1}).damage, 12u);
    EXPECT_EQ(applyEffect(s, {EffectType::InstantDamage, 0}, 0.5f).damage, 3u); // splash falloff
    EXPECT_EQ(applyEffect(s, {EffectType::InstantHealth, 0}, 1.0f, true).damage, 6u);
    EXPECT_EQ(applyEffect(s, {EffectType::InstantDamage, 0}, 1.0f, true).heal, 4u);
    EXPECT_FALSE(s.any());
    applyEffect(s, {EffectType::Poison, 0, 30.0f}, 1.0f, true);
    EXPECT_FALSE(s.any()); // undead shrug off poison
}

TEST(Effects, RegenerationHealsAndPoisonStopsAtOne) {
    EffectState s;
    applyEffect(s, {EffectType::Regeneration, 0, 45.0f});
    u16 healed = 0;
    for (int i = 0; i < 310; ++i) // just over 10 s at 30 Hz
        healed = static_cast<u16>(healed + stepEffects(s, 1.0f / 30.0f, 10).heal);
    EXPECT_EQ(healed, 4u); // one point every 2.5 s

    EffectState p;
    applyEffect(p, {EffectType::Poison, 1, 30.0f}); // every 0.625 s
    u16 health = 3;
    for (int i = 0; i < 300; ++i)
        health = static_cast<u16>(health - stepEffects(p, 1.0f / 30.0f, health).damage);
    EXPECT_EQ(health, 1u);
}

TEST(Effects, RunOutAndHungerTires) {
    EffectState s;
    applyEffect(s, {EffectType::Hunger, 0, 2.0f});
    f32 tired = 0.0f;
    for (int i = 0; i < 90; ++i)
        tired += stepEffects(s, 1.0f / 30.0f, 20).exhaustion;
    EXPECT_NEAR(tired, 0.3f, 0.01f);
    EXPECT_FALSE(s.has(EffectType::Hunger));
}

TEST(Effects, Modifiers) {
    EffectState s;
    EXPECT_FLOAT_EQ(moveSpeedScale(s), 1.0f);
    EXPECT_FLOAT_EQ(jumpVelocityScale(s), 1.0f);
    applyEffect(s, {EffectType::Speed, 1, 10.0f});
    EXPECT_FLOAT_EQ(moveSpeedScale(s), 1.4f);
    applyEffect(s, {EffectType::Slowness, 3, 10.0f});
    EXPECT_NEAR(moveSpeedScale(s), 1.4f * 0.4f, 1e-5f);
    applyEffect(s, {EffectType::Strength, 0, 10.0f});
    EXPECT_EQ(meleeDamageBonus(s), 3);
    applyEffect(s, {EffectType::Weakness, 0, 10.0f});
    EXPECT_EQ(meleeDamageBonus(s), -1);
    applyEffect(s, {EffectType::Resistance, 1, 10.0f});
    EXPECT_FLOAT_EQ(damageTakenScale(s, false), 0.6f);
    applyEffect(s, {EffectType::FireResistance, 0, 10.0f});
    EXPECT_FLOAT_EQ(damageTakenScale(s, true), 0.0f);
    applyEffect(s, {EffectType::MiningFatigue, 0, 10.0f});
    EXPECT_FLOAT_EQ(miningSpeedScale(s), 0.3f);
    applyEffect(s, {EffectType::JumpBoost, 1, 10.0f});
    EXPECT_FLOAT_EQ(jumpVelocityScale(s) * jumpVelocityScale(s), 2.0f); // twice as high
    clearEffects(s);
    EXPECT_FALSE(s.any());
}

TEST(EffectsContent, ItemKeysAndBrewTable) {
    Blocks b;
    const Content c = load(b);
    const ItemDesc& nv = c.items.info(id(c, "night_vision_potion"));
    EXPECT_TRUE(nv.isDrinkable());
    EXPECT_EQ(nv.drink.leftover, id(c, "glass_bottle"));
    ASSERT_EQ(nv.effects.size(), 1u);
    EXPECT_EQ(nv.effects[0], (EffectGrant{EffectType::NightVision, 0, 180.0f, 1.0f}));
    const ItemDesc& splash = c.items.info(id(c, "splash_healing_potion"));
    EXPECT_TRUE(splash.isSplash());
    EXPECT_FALSE(splash.isDrinkable());
    EXPECT_EQ(splash.effects[0].amplifier, 1u);
    EXPECT_FLOAT_EQ(c.items.info(id(c, "raw_chicken")).effects[0].chance, 0.3f);
    const ItemDesc& shield = c.items.info(id(c, "shield"));
    EXPECT_TRUE(shield.isShield());
    EXPECT_EQ(shield.maxStack, 1u);
    EXPECT_FLOAT_EQ(shield.shield.raiseSeconds, 0.25f);

    EXPECT_EQ(c.brewingStandBlock, b.stand);
    EXPECT_TRUE(c.isBrewingStand(b.stand));
    EXPECT_EQ(c.brewingFuel, id(c, "brimstone_dust"));
    EXPECT_EQ(c.brewsPerFuel, 20u);
    ASSERT_EQ(c.brewing.size(), 2u);
    const BrewRecipe* r = c.brewFor(id(c, "murky_potion"), id(c, "glowberry"));
    ASSERT_NE(r, nullptr);
    EXPECT_EQ(r->result, id(c, "night_vision_potion"));
    EXPECT_TRUE(c.isBrewingIngredient(id(c, "glowberry")));
    EXPECT_FALSE(c.isBrewingIngredient(id(c, "glass_bottle")));
}

TEST(EffectsContent, BadKeysAreErrors) {
    Blocks b;
    for (const char* text : {"[item a]\neffect = flying 0 10\n", "[item a]\neffect = speed 0 0\n",
                             "[item a]\nshield = 0\n", "[item a]\nsplash = maybe\n", "[brew]\na = b\n"}) {
        Content c;
        EXPECT_FALSE(loadContent(text, b.r, c).ok()) << text;
    }
}

TEST(Brewing, BrewsEveryBottleAndUsesFuel) {
    Blocks b;
    const Content c = load(b);
    BrewingState s;
    s.slots[0] = {id(c, "water_bottle"), 1};
    s.slots[2] = {id(c, "water_bottle"), 1};
    s.slots[kBrewIngredient] = {id(c, "brimstone_dust"), 1};
    EXPECT_TRUE(canBrew(c, s));
    EXPECT_FALSE(stepBrewing(c, s, 0.1f, 20.0f)); // no fuel
    EXPECT_FALSE(s.active());
    s.slots[kBrewFuel] = {id(c, "brimstone_dust"), 1};
    EXPECT_TRUE(stepBrewing(c, s, 0.1f, 20.0f));
    EXPECT_TRUE(s.active());
    EXPECT_EQ(s.fuel, 19u);
    EXPECT_TRUE(s.slots[kBrewFuel].empty());
    for (int i = 0; i < 199; ++i)
        stepBrewing(c, s, 0.1f, 20.0f);
    EXPECT_TRUE(s.active());
    EXPECT_TRUE(stepBrewing(c, s, 0.2f, 20.0f));
    EXPECT_EQ(s.slots[0].item, id(c, "murky_potion"));
    EXPECT_EQ(s.slots[2].item, id(c, "murky_potion"));
    EXPECT_TRUE(s.slots[1].empty());
    EXPECT_TRUE(s.slots[kBrewIngredient].empty());
    EXPECT_FALSE(s.active());
}

TEST(Brewing, TakingTheIngredientStopsTheBrew) {
    Blocks b;
    const Content c = load(b);
    BrewingState s;
    s.fuel = 5;
    s.slots[1] = {id(c, "murky_potion"), 1};
    s.slots[kBrewIngredient] = {id(c, "glowberry"), 3};
    stepBrewing(c, s, 5.0f, 20.0f);
    EXPECT_TRUE(s.active());
    s.slots[kBrewIngredient] = {};
    EXPECT_TRUE(stepBrewing(c, s, 0.1f, 20.0f));
    EXPECT_FALSE(s.active());
    EXPECT_EQ(s.slots[1].item, id(c, "murky_potion"));
}

TEST(Brewing, SlotsAcceptOnlyTheirItems) {
    Blocks b;
    const Content c = load(b);
    EXPECT_TRUE(brewingAccepts(c, 0, {id(c, "water_bottle"), 1}));
    EXPECT_TRUE(brewingAccepts(c, 1, {id(c, "night_vision_potion"), 1}));
    EXPECT_FALSE(brewingAccepts(c, 0, {id(c, "glowberry"), 1}));
    EXPECT_TRUE(brewingAccepts(c, kBrewIngredient, {id(c, "glowberry"), 1}));
    EXPECT_FALSE(brewingAccepts(c, kBrewIngredient, {id(c, "shield"), 1}));
    EXPECT_TRUE(brewingAccepts(c, kBrewFuel, {id(c, "brimstone_dust"), 1}));
    EXPECT_FALSE(brewingAccepts(c, kBrewFuel, {id(c, "glowberry"), 1}));
}

TEST(Brewing, SaveRoundTrip) {
    Blocks b;
    const Content c = load(b);
    SavedBrewingStand st{{3, -4, 5}, {}};
    st.state.fuel = 7;
    st.state.slots[0] = {id(c, "murky_potion"), 1};
    st.state.slots[kBrewIngredient] = {id(c, "glowberry"), 2};
    st.state.brewing = id(c, "glowberry");
    st.state.brewSeconds = 4.5f;
    const std::string text = encodeBrewingStands(std::span(&st, 1), c.items);
    std::vector<std::string> warnings;
    const auto back = decodeBrewingStands(text, c.items, &warnings);
    EXPECT_TRUE(warnings.empty());
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].voxel, st.voxel);
    EXPECT_EQ(back[0].state, st.state);
}

TEST(Shield, OffhandSlotTakesOnlyShields) {
    Blocks b;
    const Content c = load(b);
    Inventory inv;
    inv.add(c.items, {id(c, "shield"), 1});
    inv.add(c.items, {id(c, "glowberry"), 5});
    EXPECT_FALSE(inv.move(c.items, 1, kOffhandSlot));
    EXPECT_TRUE(inv.equip(c.items, 0));
    EXPECT_EQ(inv.offhand().item, id(c, "shield"));
    EXPECT_TRUE(inv.slot(0).empty());
    EXPECT_EQ(inv.count(id(c, "shield")), 0u); // worn, not storage
    EXPECT_FALSE(inv.move(c.items, kOffhandSlot, 1)); // would swap berries into the offhand
    EXPECT_TRUE(inv.move(c.items, kOffhandSlot, 5));
    EXPECT_TRUE(inv.offhand().empty());
}

TEST(Shield, PlayerSaveKeepsEffectsAndOffhand) {
    Blocks b;
    const Content c = load(b);
    SavedPlayer p;
    p.name = "Dante";
    applyEffect(p.effects, {EffectType::WaterBreathing, 0, 123.5f});
    applyEffect(p.effects, {EffectType::Strength, 1, 10.0f});
    p.inventory.setSlot(kOffhandSlot, {id(c, "shield"), 1, 0, 12});
    std::vector<std::string> warnings;
    const auto back = decodeSavedPlayers(encodeSavedPlayers(std::span(&p, 1), c.items), c.items, &warnings);
    EXPECT_TRUE(warnings.empty()) << (warnings.empty() ? "" : warnings[0]);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(back[0].effects.level(EffectType::Strength), 2u);
    EXPECT_FLOAT_EQ(back[0].effects.get(EffectType::WaterBreathing).seconds, 123.5f);
    EXPECT_EQ(back[0].inventory.offhand(), p.inventory.offhand());
}

TEST(EffectsProtocol, EffectsShieldAndMoveScalesRoundTrip) {
    net::ServerUpdate u;
    net::EntityState e;
    e.id = 9;
    e.kind = net::EntityKind::Player;
    e.effects = effectBit(EffectType::Invisibility) | effectBit(EffectType::Speed);
    e.shield = 77;
    e.blocking = true;
    net::EntityState m;
    m.id = 10;
    m.kind = net::EntityKind::Monster;
    m.effects = effectBit(EffectType::Poison);
    u.entities = {e, m};
    net::CommandAck a;
    a.player = 1;
    a.state.speedScale = 1.4f;
    a.state.jumpScale = 1.2f;
    a.state.slowFalling = true;
    u.acks = {a};
    u.effects = {{1, {{static_cast<u8>(EffectType::Speed), 1, 90}}}};
    net::ContainerSnapshot cs;
    cs.player = 1;
    cs.kind = net::ContainerKind::BrewingStand;
    cs.slots.resize(kBrewSlots);
    u.containers = {cs};
    const auto bytes = net::encodeMessage(net::Message{u});
    const auto msg = net::decodeMessage(bytes);
    ASSERT_TRUE(msg);
    const auto& d = std::get<net::ServerUpdate>(*msg);
    ASSERT_EQ(d.entities.size(), 2u);
    EXPECT_EQ(d.entities[0].effects, e.effects);
    EXPECT_EQ(d.entities[0].shield, 77u);
    EXPECT_TRUE(d.entities[0].blocking);
    EXPECT_EQ(d.entities[1].effects, m.effects);
    ASSERT_EQ(d.acks.size(), 1u);
    EXPECT_FLOAT_EQ(d.acks[0].state.speedScale, 1.4f);
    EXPECT_FLOAT_EQ(d.acks[0].state.jumpScale, 1.2f);
    EXPECT_TRUE(d.acks[0].state.slowFalling);
    EXPECT_EQ(d.effects, u.effects);
    ASSERT_EQ(d.containers.size(), 1u);
    EXPECT_EQ(d.containers[0].kind, net::ContainerKind::BrewingStand);
}
