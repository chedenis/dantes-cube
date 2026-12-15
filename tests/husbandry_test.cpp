// Animal husbandry (docs/husbandry.md): breeding with food, babies that grow,
// taming pets that sit, follow and guard, shearing, milking, dyeing, eggs,
// kept creatures saved and restored, and the player's use press in the Sim.
#include <gtest/gtest.h>

#include <algorithm>
#include <numbers>

#include "blocks.hpp"
#include "combat.hpp"
#include "husbandry.hpp"
#include "item_content.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/creatures/model.hpp"
#include "dc/creatures/system.hpp"
#include "dc/net/protocol.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"

using namespace dc;
using namespace dc::creatures;

namespace {

constexpr f32 kDt = 1.0f / 30.0f;
constexpr u64 kOwner = 0xC0FFEEull;

// Flat grass (top surface at y = 0) in a square of chunks around the origin.
struct Field {
    world::BlockRegistry reg;
    world::CoreBlocks core = world::registerCoreBlocks(reg);
    world::World world{reg};
    worldgen::Generator gen{reg, worldgen::Seed{7}, {}};
    net::EntityId nextId = 1000;
    std::unique_ptr<CreatureSystem> sys;
    net::Tick tick = 0;

    Field() {
        for (i32 cz = -2; cz < 2; ++cz)
            for (i32 cx = -2; cx < 2; ++cx) {
                world::ChunkData ground(core.dirt);
                for (i32 z = 0; z < 32; ++z)
                    for (i32 x = 0; x < 32; ++x)
                        ground.set(ivec3(x, 31, z), core.grass);
                world.insertChunk(world::ChunkCoord(cx, -1, cz), std::move(ground));
                world.insertChunk(world::ChunkCoord(cx, 0, cz), world::ChunkData(world::kAir));
                world.insertChunk(world::ChunkCoord(cx, 1, cz), world::ChunkData(world::kAir));
            }
        std::vector<world::ChunkCoord> dirty;
        world.drainDirty(dirty);
        CreatureEnv env;
        env.world = &world;
        env.generator = &gen;
        env.allocateId = [this] { return nextId++; };
        env.damagePlayer = [](net::PlayerId, u16, DamageCause) {};
        env.seed = 42;
        CreatureConfig cfg;
        cfg.capPerPlayer.fill(0);
        sys = std::make_unique<CreatureSystem>(std::move(env), cfg);
    }
    ArchetypeId id(std::string_view name) const { return *sys->catalog().find(name); }
    void run(u32 ticks, std::span<const Observer> players) {
        for (u32 i = 0; i < ticks; ++i)
            sys->tick(++tick, kDt, players);
    }
    void run(u32 ticks, const Observer& o) { run(ticks, std::span(&o, 1)); }
    net::EntityId tame(net::EntityId pet, std::string_view food) {
        const Observer owner(1, 1, vec3(0.5f), kOwner, food);
        for (int i = 0; i < 60; ++i) {
            const FeedResult r = sys->feed(pet, food, owner);
            if (r == FeedResult::Tamed)
                return pet;
            EXPECT_EQ(r, FeedResult::TameFailed);
        }
        ADD_FAILURE() << "never tamed";
        return pet;
    }
};

// Highest point of a posed model (for size comparisons).
f32 topOf(const std::vector<PosedBox>& boxes) {
    f32 top = -1e9f;
    for (const PosedBox& b : boxes)
        top = std::max(top, b.center.y + b.halfExtents.y);
    return top;
}

// Mean height of the parts (sitting lowers the body as a whole).
f32 meanHeight(const std::vector<PosedBox>& boxes) {
    f32 sum = 0.0f;
    for (const PosedBox& b : boxes)
        sum += b.center.y;
    return sum / static_cast<f32>(std::max<usize>(boxes.size(), 1));
}

} // namespace

TEST(Husbandry, FarmAnimalsAndPetsAreInTheRoster) {
    const Catalog& c = defaultCatalog();
    for (const char* name : {"sheep", "cow", "fox", "cat", "chicken", "duck", "rabbit", "fawn"}) {
        const auto id = c.find(name);
        ASSERT_TRUE(id) << name;
        EXPECT_TRUE(c.get(*id).husbandry.breeds()) << name;
    }
    EXPECT_TRUE(c.get(*c.find("fox")).husbandry.tameable());
    EXPECT_TRUE(c.get(*c.find("cat")).husbandry.tameable());
    EXPECT_TRUE(c.get(*c.find("fox")).husbandry.guards);
    EXPECT_FALSE(c.get(*c.find("sheep")).husbandry.tameable());
    EXPECT_EQ(c.get(*c.find("sheep")).husbandry.shearItems.size(), c.get(*c.find("sheep")).model.palettes.size());
    EXPECT_EQ(c.get(*c.find("chicken")).husbandry.layItem, "egg");
    EXPECT_EQ(c.get(*c.find("cow")).husbandry.milkInto, "milk_bucket");
}

TEST(Husbandry, TwoFedAnimalsMakeABabyThatGrowsUp) {
    Field f;
    const net::EntityId a = f.sys->spawn(f.id("sheep"), vec3(3.5f, 0.0f, 0.5f));
    const net::EntityId b = f.sys->spawn(f.id("sheep"), vec3(7.5f, 0.0f, 0.5f));
    const Observer farmer(1, 1, vec3(5.5f, 0.0f, 8.5f), kOwner);
    EXPECT_EQ(f.sys->feed(a, "dirt", farmer), FeedResult::Refused);
    EXPECT_EQ(f.sys->feed(a, "wheat", farmer), FeedResult::InLove);
    EXPECT_EQ(f.sys->feed(a, "wheat", farmer), FeedResult::Refused) << "already in love";
    EXPECT_EQ(f.sys->feed(b, "wheat", farmer), FeedResult::InLove);
    EXPECT_TRUE(f.sys->info(a)->state.creatureFlags & net::kCreatureInLove);
    EXPECT_TRUE(f.sys->info(a)->persistent);
    net::EntityId baby = net::kInvalidEntity;
    for (int t = 0; t < 600 && baby == net::kInvalidEntity; ++t) {
        f.run(1, farmer);
        std::vector<net::EntityState> states;
        f.sys->appendStates(states);
        for (const net::EntityState& s : states)
            if (s.id != a && s.id != b)
                baby = s.id;
    }
    ASSERT_NE(baby, net::kInvalidEntity) << "the pair never bred";
    const CreatureInfo kid = *f.sys->info(baby);
    EXPECT_EQ(kid.state.archetype, f.id("sheep"));
    EXPECT_LT(kid.state.growth, 10);
    EXPECT_TRUE(kid.persistent);
    EXPECT_FALSE(f.sys->info(a)->state.creatureFlags & net::kCreatureInLove);
    EXPECT_EQ(f.sys->feed(a, "wheat", farmer), FeedResult::Refused) << "parents rest before breeding again";
    // Babies cannot breed or be sheared; food makes them grow faster.
    EXPECT_FALSE(f.sys->shear(baby));
    const u8 before = f.sys->info(baby)->state.growth;
    EXPECT_EQ(f.sys->feed(baby, "wheat", farmer), FeedResult::Grew);
    EXPECT_GT(f.sys->info(baby)->state.growth, before + 20);
    for (int i = 0; i < 12; ++i)
        f.sys->feed(baby, "wheat", farmer);
    EXPECT_EQ(f.sys->info(baby)->state.growth, 255);
}

TEST(Husbandry, ATamedPetSitsFollowsAndComesWhenLeftBehind) {
    Field f;
    const net::EntityId fox = f.sys->spawn(f.id("fox"), vec3(0.5f, 0.0f, 0.5f));
    const Observer stranger(2, 2, vec3(0.5f), 0);
    EXPECT_EQ(f.sys->feed(fox, "glowberry", stranger), FeedResult::Refused) << "taming needs an owner";
    f.tame(fox, "glowberry");
    CreatureInfo info = *f.sys->info(fox);
    EXPECT_EQ(info.ownerKey, kOwner);
    EXPECT_TRUE(info.persistent);
    EXPECT_TRUE(info.state.creatureFlags & net::kCreatureTamed);
    EXPECT_TRUE(info.state.creatureFlags & net::kCreatureSitting) << "a new pet sits";
    EXPECT_FALSE(f.sys->toggleSitting(fox, 0x1234)) << "only the owner gives orders";

    // Sitting: it stays put while the owner walks off.
    Observer owner(1, 1, vec3(8.5f, 0.0f, 0.5f), kOwner);
    f.run(150, owner);
    EXPECT_LT(glm::distance(f.sys->info(fox)->state.position, vec3(0.5f, 0.0f, 0.5f)), 1.0f);
    EXPECT_EQ(f.sys->info(fox)->behaviour, Behaviour::Sit);

    // Standing: it follows.
    EXPECT_EQ(f.sys->toggleSitting(fox, kOwner), std::optional<bool>(false));
    f.run(300, owner);
    EXPECT_LT(glm::distance(f.sys->info(fox)->state.position, owner.position), 6.0f) << "did not follow";

    // Far behind: it catches up by appearing near the owner.
    owner.position = vec3(-40.5f, 0.0f, -30.5f);
    f.run(120, owner);
    EXPECT_LT(glm::distance(f.sys->info(fox)->state.position, owner.position), 8.0f) << "was left behind";
}

TEST(Husbandry, PetsDefendTheirOwner) {
    Field f;
    const net::EntityId fox = f.sys->spawn(f.id("fox"), vec3(0.5f, 0.0f, 0.5f));
    f.tame(fox, "raw_chicken");
    f.sys->toggleSitting(fox, kOwner);
    const net::EntityId rabbit = f.sys->spawn(f.id("rabbit"), vec3(3.5f, 0.0f, 3.5f));
    const Observer owner(1, 1, vec3(1.5f, 0.0f, 1.5f), kOwner);
    // Whatever the owner attacks, the guarding pet attacks too.
    f.run(1, owner); // the system learns who is near (and their keys)
    Hit hit;
    hit.amount = 1;
    hit.attacker = owner.player;
    hit.from = owner.position;
    ASSERT_TRUE(f.sys->hit(rabbit, hit));
    const u16 hp = f.sys->info(rabbit)->state.health;
    f.run(150, owner);
    const auto after = f.sys->info(rabbit);
    EXPECT_TRUE(!after || after->state.health < hp) << "the fox never bit";
}

TEST(Husbandry, ShearingDyeingAndRegrowing) {
    Field f;
    const net::EntityId sheep = f.sys->spawn(f.id("sheep"), vec3(0.5f, 0.0f, 0.5f));
    EXPECT_TRUE(f.sys->dye(sheep, "red_dye"));
    EXPECT_FALSE(f.sys->dye(sheep, "red_dye")) << "already red";
    EXPECT_FALSE(f.sys->dye(sheep, "wheat"));
    EXPECT_EQ(f.sys->info(sheep)->state.variant, 1);
    EXPECT_EQ(f.sys->shear(sheep), std::optional<u8>(1)) << "red cloth";
    EXPECT_FALSE(f.sys->shear(sheep)) << "bare";
    EXPECT_TRUE(f.sys->info(sheep)->state.creatureFlags & net::kCreatureSheared);
    const Observer near(1, 1, vec3(6.5f, 0.0f, 0.5f));
    f.run(static_cast<u32>(95.0f / kDt), near);
    EXPECT_FALSE(f.sys->info(sheep)->state.creatureFlags & net::kCreatureSheared) << "fleece regrows";
    EXPECT_TRUE(f.sys->shear(sheep));
}

TEST(Husbandry, CowsGiveMilkIntoAnEmptyBucket) {
    Field f;
    const net::EntityId cow = f.sys->spawn(f.id("cow"), vec3(0.5f, 0.0f, 0.5f));
    const net::EntityId sheep = f.sys->spawn(f.id("sheep"), vec3(4.5f, 0.0f, 0.5f));
    EXPECT_TRUE(f.sys->milkable(cow, "copper_bucket"));
    EXPECT_FALSE(f.sys->milkable(cow, "wheat"));
    EXPECT_FALSE(f.sys->milkable(sheep, "copper_bucket"));
}

TEST(Husbandry, KeptCreaturesSaveAndComeBack) {
    std::vector<SavedCreature> saved;
    {
        Field f;
        const net::EntityId fox = f.sys->spawn(f.id("fox"), vec3(2.5f, 0.0f, 2.5f));
        f.sys->spawn(f.id("sheep"), vec3(-4.5f, 0.0f, 2.5f)); // wild: not kept
        f.tame(fox, "glowberry");
        f.sys->savePersistent(saved);
    }
    ASSERT_EQ(saved.size(), 1u);
    EXPECT_EQ(saved[0].archetype, "fox");
    EXPECT_EQ(saved[0].ownerKey, kOwner);
    EXPECT_TRUE(saved[0].sitting);

    // Text round trip.
    const std::string text = sim::Husbandry::encode(saved);
    std::vector<std::string> warnings;
    const std::vector<SavedCreature> back = sim::Husbandry::decode(text + "bogus line\n", &warnings);
    ASSERT_EQ(back.size(), 1u);
    EXPECT_EQ(warnings.size(), 1u);
    EXPECT_EQ(back[0].archetype, "fox");
    EXPECT_EQ(back[0].ownerKey, kOwner);
    EXPECT_NEAR(back[0].position.x, saved[0].position.x, 1e-3f);

    // Restored into a new world it is still the owner's pet.
    Field f;
    f.sys->restore(back);
    f.run(20, Observer(1, 1, vec3(0.5f), kOwner));
    std::vector<net::EntityState> states;
    f.sys->appendStates(states);
    ASSERT_EQ(states.size(), 1u);
    const CreatureInfo info = *f.sys->info(states[0].id);
    EXPECT_EQ(info.ownerKey, kOwner);
    EXPECT_TRUE(info.state.creatureFlags & net::kCreatureSitting);
}

TEST(Husbandry, HensLayEggs) {
    Field f;
    SavedCreature hen;
    hen.archetype = "chicken";
    hen.position = vec3(0.5f, 0.0f, 0.5f);
    hen.health = 4;
    hen.layTimer = 1.0f;
    f.sys->restore(std::span(&hen, 1));
    f.run(90, Observer(1, 1, vec3(4.5f, 0.0f, 0.5f)));
    std::vector<Laid> laid;
    f.sys->drainLaid(laid);
    ASSERT_EQ(laid.size(), 1u);
    EXPECT_EQ(laid[0].archetype, f.id("chicken"));
}

TEST(Husbandry, BabiesSitAndShearedPoses) {
    const Catalog& c = defaultCatalog();
    const auto& sheep = c.get(*c.find("sheep")).model;
    std::vector<PosedBox> grown, baby, bare, sitting;
    PoseInput in;
    poseModel(sheep, in, grown);
    in.growth = 0.0f;
    poseModel(sheep, in, baby);
    in.growth = 1.0f;
    in.sheared = true;
    poseModel(sheep, in, bare);
    in.sheared = false;
    in.anim = Anim::Sit;
    poseModel(sheep, in, sitting);
    EXPECT_LT(topOf(baby), topOf(grown) * 0.8f);
    EXPECT_LT(bare.size(), grown.size()) << "fleece hidden";
    EXPECT_LT(sitting[0].center.y, grown[0].center.y - 0.1f) << "the body sits lower";
    EXPECT_GT(meanHeight(sitting), 0.2f) << "not lying flat";
}

// ---- In the Sim: the player's use press on an animal --------------------------

namespace {

struct Farm {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    std::shared_ptr<const items::Content> content = game::loadGameContent(r, DC_CONTENT_FILE);
    std::unique_ptr<sim::Sim> s;
    net::PlayerId p = net::kInvalidPlayer;
    u32 seq = 0;

    Farm() {
        sim::SimConfig c;
        c.viewRadiusChunks = 1;
        c.spawnCreatures = false;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.generator.lakeDensity = 0.0f;
        c.generator.lavaPoolDensity = 0.0f;
        c.content = content;
        s = std::make_unique<sim::Sim>(r, c);
        p = s->addPlayer("farmer");
        for (int i = 0; i < 30; ++i)
            step(false);
    }
    items::ItemId item(const char* name) const { return content->items.find(name).value_or(items::kNoItem); }
    // A command looking along +X, a little down, at whatever stands 2 m ahead.
    void step(bool use) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.move.yaw = -std::numbers::pi_v<f32> * 0.5f;
        c.pitch = -0.45f;
        c.use = use;
        c.selectedSlot = 0;
        s->tick(std::span(&c, 1));
    }
    void click() {
        step(true);
        step(false);
    }
    net::EntityId spawnAhead(const char* name) {
        const vec3 feet = s->player(p)->move.position;
        return s->creatureSystem().spawn(*s->creatureSystem().catalog().find(name), feet + vec3(2.0f, 0.0f, 0.0f));
    }
    u32 dropped(items::ItemId it) const {
        u32 n = 0;
        for (const sim::Sim::DroppedItem& d : s->droppedItems())
            n += d.stack.item == it ? d.stack.count : 0u;
        return n;
    }
};

} // namespace

TEST(HusbandrySim, UsingFoodShearsAndBucketsOnAnimals) {
    Farm f;
    const net::EntityId sheep = f.spawnAhead("sheep");
    // Wheat puts the sheep in love and is used up.
    f.s->give(f.p, {f.item("wheat"), 2, 0});
    f.click();
    EXPECT_EQ(f.s->player(f.p)->inventory.slot(0).count, 1);
    EXPECT_TRUE(f.s->creatureSystem().info(sheep)->state.creatureFlags & net::kCreatureInLove);
    // Holding use does not feed again.
    f.step(true);
    f.step(true);
    f.step(false);
    EXPECT_EQ(f.s->player(f.p)->inventory.slot(0).count, 1);

    // Shears: cloth falls and the shears wear.
    Farm g;
    const net::EntityId woolly = g.spawnAhead("sheep");
    g.s->give(g.p, {g.item("shears"), 1, 0});
    g.click();
    EXPECT_TRUE(g.s->creatureSystem().info(woolly)->state.creatureFlags & net::kCreatureSheared);
    EXPECT_GE(g.dropped(g.item("cloth_white")), 1u);
    EXPECT_GT(g.s->player(g.p)->inventory.slot(0).wear, 0);

    // Bucket: milk.
    Farm h;
    h.spawnAhead("cow");
    h.s->give(h.p, {h.item("copper_bucket"), 1, 0});
    h.click();
    EXPECT_EQ(h.s->player(h.p)->inventory.slot(0).item, h.item("milk_bucket"));
}

TEST(HusbandrySim, OwnerKeysAreStableAndDistinct) {
    EXPECT_EQ(sim::Husbandry::ownerKey("ches"), sim::Husbandry::ownerKey("ches"));
    EXPECT_NE(sim::Husbandry::ownerKey("ches"), sim::Husbandry::ownerKey("dana"));
    EXPECT_NE(sim::Husbandry::ownerKey(""), 0u);
}

TEST(HusbandrySim, MilkIsDrinkableAndEggsFry) {
    Farm f;
    const items::ItemDesc& milk = f.content->items.info(f.item("milk_bucket"));
    EXPECT_GT(milk.food.points, 0);
    EXPECT_TRUE(milk.food.alwaysEdible);
    EXPECT_EQ(milk.food.leftover, f.item("copper_bucket"));
    EXPECT_EQ(f.content->items.info(f.item("egg")).food.points, 0) << "raw eggs are an ingredient";
    EXPECT_GT(f.content->items.info(f.item("fried_egg")).food.points, 0);
}

// Integration pass: taming and breeding count towards advancements.
TEST(HusbandrySim, TamingAndBreedingCountAsStatistics) {
    Farm f;
    const net::EntityId fox = f.spawnAhead("fox");
    f.s->give(f.p, {f.item("raw_chicken"), 60, 0});
    for (int i = 0; i < 60 && !(f.s->creatureSystem().info(fox)->state.creatureFlags & net::kCreatureTamed); ++i)
        f.click();
    ASSERT_TRUE(f.s->creatureSystem().info(fox)->state.creatureFlags & net::kCreatureTamed);
    EXPECT_EQ(f.s->player(f.p)->stats.get("tamed"), 1u);

    // Two sheep of the player's put in love make a pair: one "bred".
    Farm g;
    g.s->give(g.p, {g.item("wheat"), 4, 0});
    const net::EntityId first = g.spawnAhead("sheep");
    g.click();
    ASSERT_TRUE(g.s->creatureSystem().info(first)->state.creatureFlags & net::kCreatureInLove);
    EXPECT_EQ(g.s->player(g.p)->stats.get("bred"), 0u) << "one in love is not a pair yet";
    g.s->creatureSystem().despawn(first);
    g.step(false);
    const net::EntityId second = g.spawnAhead("sheep");
    g.click();
    ASSERT_TRUE(g.s->creatureSystem().info(second)->state.creatureFlags & net::kCreatureInLove);
    EXPECT_EQ(g.s->player(g.p)->stats.get("bred"), 1u);
}
