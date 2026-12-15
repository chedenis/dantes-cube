// Items and crafting hot paths: every block break adds to an inventory, every
// craft checks and applies a recipe, and the nature pass runs on every
// generated surface chunk. Budgets: docs/performance-budgets.md.

#include <benchmark/benchmark.h>

#include "blocks.hpp"
#include "dc/items/content.hpp"
#include "dc/items/brewing.hpp"
#include "dc/items/campfire.hpp"
#include "dc/items/effects.hpp"
#include "dc/items/furnace.hpp"
#include "dc/items/hunger.hpp"
#include "dc/items/inventory.hpp"
#include "dc/items/tools.hpp"
#include "nature_features.hpp"

using namespace dc;

namespace {

constexpr const char* kContent = R"(
[item stick]
kind = material
[recipe planks]
in = oak_log
out = 4 oak_planks
[recipe sticks]
in = 2 oak_planks
out = 4 stick
[item stone_pickaxe]
kind = tool
tool = pickaxe
tier = stone
speed = 2.5
durability = 132
[mining pickaxe]
wood = stone cobblestone
stone = iron_ore
)";

struct Fixture {
    world::BlockRegistry r;
    game::GameBlocks b = game::registerGameBlocks(r);
    items::Content c;
    Fixture() { items::loadContent(kContent, r, c); }
};

Fixture& fixture() {
    static Fixture f;
    return f;
}

void BM_InventoryPickup(benchmark::State& state) {
    Fixture& f = fixture();
    const items::ItemId stone = f.c.items.itemForBlock(f.b.core.stone);
    const items::ItemId dirt = f.c.items.itemForBlock(f.b.core.dirt);
    items::Inventory inv;
    for (u32 i = 0; i < items::kInventorySlots - 2; ++i)
        inv.setSlot(i, {static_cast<items::ItemId>(10 + i), 5, 0}); // a full, mixed backpack
    for (auto _ : state) {
        benchmark::DoNotOptimize(inv.add(f.c.items, {stone, 1, 0}));
        benchmark::DoNotOptimize(inv.add(f.c.items, {dirt, 1, 0}));
        inv.remove(stone, 1);
        inv.remove(dirt, 1);
    }
}
BENCHMARK(BM_InventoryPickup);

void BM_CraftRecipe(benchmark::State& state) {
    Fixture& f = fixture();
    const items::Recipe& planks = f.c.recipes.get(f.c.recipes.find("planks"));
    const items::Recipe& sticks = f.c.recipes.get(f.c.recipes.find("sticks"));
    const items::ItemId log = f.c.items.itemForBlock(f.b.surface.oakLog);
    const items::ItemId stick = f.c.items.find("stick").value();
    items::Inventory inv;
    for (auto _ : state) {
        inv.add(f.c.items, {log, 1, 0});
        benchmark::DoNotOptimize(inv.craft(f.c.items, planks));
        benchmark::DoNotOptimize(inv.craft(f.c.items, sticks));
        benchmark::DoNotOptimize(inv.craft(f.c.items, sticks));
        inv.remove(stick, 8);
    }
}
BENCHMARK(BM_CraftRecipe);

// Mining: the client asks for the break time every frame while a block is
// held, and the server checks it, picks the drop and wears the tool per break.
void BM_ToolBreakTime(benchmark::State& state) {
    Fixture& f = fixture();
    const items::ItemStack pick{f.c.items.find("stone_pickaxe").value(), 1, 0};
    const world::BlockId blocks[] = {f.b.core.stone, f.b.core.dirt, f.b.worldgen.ironOre, f.b.surface.oakLog};
    u32 i = 0;
    for (auto _ : state) {
        const world::BlockId b = blocks[i++ & 3u];
        benchmark::DoNotOptimize(items::breakSeconds(f.c, f.r, b, pick));
        benchmark::DoNotOptimize(items::canHarvest(f.c, b, pick));
        items::ItemStack worn = pick;
        benchmark::DoNotOptimize(items::addWear(f.c, worn));
    }
}
BENCHMARK(BM_ToolBreakTime);

// Every break on the server: leaves roll three chance drops on top of the
// fixed drop (sticks, a sapling, an apple).
void BM_HarvestLeafDrops(benchmark::State& state) {
    static const std::pair<world::BlockRegistry, items::Content> g = [] {
        std::pair<world::BlockRegistry, items::Content> out;
        world::registerCoreBlocks(out.first);
        out.first.add(world::BlockDesc::uniform("bench_leaves", "stone"));
        items::loadContent("[item stick]\n[item apple]\n[drop bench_leaves]\nitem = none\nkeep = shears\n"
                           "chance = stick 1 20%\nchance = dirt 1 5%\nchance = apple 1 1%\n",
                           out.first, out.second);
        return out;
    }();
    const world::BlockId leaves = g.first.find("bench_leaves").value();
    u64 seed = 0;
    for (auto _ : state)
        benchmark::DoNotOptimize(items::harvestDrops(g.second, leaves, {}, ++seed));
}
BENCHMARK(BM_HarvestLeafDrops);

// A sapling growing: the tree's shape plus the room check, once per grown tree.
void BM_GrowSapling(benchmark::State& state) {
    Fixture& f = fixture();
    static const auto growth = game::makeTreeGrowth(f.r);
    const world::BlockId sapling = f.r.find("oak_sapling").value();
    const world::BlockId grass = f.b.core.grass;
    const auto at = [&](ivec3 v) { return v.y < 0 ? grass : v == ivec3(0) ? sapling : world::kAir; };
    std::vector<std::pair<ivec3, world::BlockId>> out;
    u64 seed = 0;
    for (auto _ : state) {
        out.clear();
        growth->grow(at, ivec3(0), sapling, ++seed, out);
        benchmark::DoNotOptimize(out.data());
    }
}
BENCHMARK(BM_GrowSapling);

// A crop stage growing on dry farmland: the worst case, every attempt scans
// the 9x2x9 blocks around it for water before rolling.
void BM_GrowCropDry(benchmark::State& state) {
    Fixture& f = fixture();
    static const auto growth = game::makeGameGrowth(f.r);
    const world::BlockId crop = f.r.find("wheat_crop").value();
    const world::BlockId farmland = f.r.find("farmland").value();
    const auto at = [&](ivec3 v) { return v.y < 0 ? farmland : v == ivec3(0) ? crop : world::kAir; };
    std::vector<std::pair<ivec3, world::BlockId>> out;
    u64 seed = 0;
    for (auto _ : state) {
        out.clear();
        growth->grow(at, ivec3(0), crop, ++seed * 0x9E3779B97F4A7C15ull, out);
        benchmark::DoNotOptimize(out.data());
    }
}
BENCHMARK(BM_GrowCropDry);

// A ripe melon stem on dry farmland: the water scan, then the four sides for
// a fruit already there and a free spot of soil (game::makePlantGrowth).
void BM_GrowRipeStemDry(benchmark::State& state) {
    Fixture& f = fixture();
    static const auto growth = game::makeGameGrowth(f.r);
    const world::BlockId stem = f.r.find("melon_stem_3").value();
    const world::BlockId farmland = f.r.find("farmland").value();
    const auto at = [&](ivec3 v) { return v.y < 0 ? farmland : v == ivec3(0) ? stem : world::kAir; };
    std::vector<std::pair<ivec3, world::BlockId>> out;
    u64 seed = 0;
    for (auto _ : state) {
        out.clear();
        growth->grow(at, ivec3(0), stem, ++seed * 0x9E3779B97F4A7C15ull, out);
        benchmark::DoNotOptimize(out.data());
    }
}
BENCHMARK(BM_GrowRipeStemDry);

// Surface chunk with trees, plants and pockets; compare BM_GenerateChunk.
void BM_GenerateChunkWithNature(benchmark::State& state) {
    Fixture& f = fixture();
    static const worldgen::Generator gen = [&] {
        worldgen::Generator g(f.r, worldgen::Seed{1});
        g.addFeaturePass(game::makeNatureFeatures(f.r));
        return g;
    }();
    i32 x = static_cast<i32>(state.thread_index()) * 1000000;
    for (auto _ : state)
        benchmark::DoNotOptimize(gen.generate({x++, 0, 0}));
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_GenerateChunkWithNature);

// The server steps every furnace every tick; finding the smelting recipe
// scans the recipe book (about 250 recipes in the game's content).
void BM_FurnaceStep(benchmark::State& state) {
    static const std::pair<Fixture*, items::Content> setup = [] {
        Fixture& f = fixture();
        std::string text = std::string(kContent) +
                           "[item coal]\n[fuel]\ncoal = 8\n[recipe stone]\nin = cobblestone\nout = stone\n"
                           "station = furnace\n";
        for (int i = 0; i < 250; ++i)
            text += "[recipe filler" + std::to_string(i) + "]\nin = 2 oak_planks\nout = stick\n";
        items::Content c;
        items::loadContent(text, f.r, c);
        return std::pair{&f, std::move(c)};
    }();
    const items::Content& c = setup.second;
    (void)setup.first;
    items::FurnaceState furnace;
    const items::ItemId cobble = *c.items.find("cobblestone");
    const items::ItemId coal = *c.items.find("coal");
    for (auto _ : state) {
        if (furnace.slots[items::kFurnaceInput].empty())
            furnace = {};
        if (furnace.slots[items::kFurnaceInput].empty())
            furnace.slots[items::kFurnaceInput] = {cobble, 64, 0, 0};
        if (furnace.slots[items::kFurnaceFuel].empty())
            furnace.slots[items::kFurnaceFuel] = {coal, 64, 0, 0};
        benchmark::DoNotOptimize(items::stepFurnace(c, furnace, 1.0f / 30.0f, 10.0f));
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_FurnaceStep);

// Every player, every tick: hunger (healing, starving) plus a little exhaustion.
void BM_HungerStep(benchmark::State& state) {
    items::HungerState h;
    u16 health = 10;
    for (auto _ : state) {
        items::addExhaustion(h, 0.02f);
        items::HungerStep st = items::stepHunger(h, health, 20, 1.0f / 30.0f);
        health = static_cast<u16>(std::min(20, health + st.heal - st.starve));
        benchmark::DoNotOptimize(health);
        if (health >= 20)
            health = 10;
        if (h.food < 6)
            h = {};
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_HungerStep);

// Every campfire with food on it, every tick, among 250 other recipes.
void BM_CampfireStep(benchmark::State& state) {
    static auto setup = [] {
        Fixture& f = fixture();
        std::string text = std::string(kContent) +
                           "[item raw_fish]\nfood = 2 0.1\n[item cooked_fish]\nfood = 5 0.6\n"
                           "[recipe cooked_fish]\nin = raw_fish\nout = cooked_fish\nstation = furnace\n";
        for (int i = 0; i < 250; ++i)
            text += "[recipe filler" + std::to_string(i) + "]\nin = 2 oak_planks\nout = stick\n";
        items::Content c;
        items::loadContent(text, f.r, c);
        return std::pair{&f, std::move(c)};
    }();
    const items::Content& c = setup.second;
    const items::ItemId fish = *c.items.find("raw_fish");
    items::CampfireState fire;
    std::vector<items::ItemStack> done;
    for (auto _ : state) {
        while (items::addToCampfire(c, fire, fish)) {
        }
        done.clear();
        items::stepCampfire(c, fire, 1.0f / 30.0f, 30.0f, done);
        benchmark::DoNotOptimize(done.data());
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_CampfireStep);

// Every player's (and affected creature's) effects step every tick: a
// handful of active effects, regeneration and poison ticking.
void BM_EffectsStep(benchmark::State& state) {
    items::EffectState fx;
    items::applyEffect(fx, {items::EffectType::Speed, 1, 1e9f, 1.0f});
    items::applyEffect(fx, {items::EffectType::Regeneration, 0, 1e9f, 1.0f});
    items::applyEffect(fx, {items::EffectType::Poison, 0, 1e9f, 1.0f});
    items::applyEffect(fx, {items::EffectType::NightVision, 0, 1e9f, 1.0f});
    u16 health = 10;
    for (auto _ : state) {
        items::EffectStep step = items::stepEffects(fx, 1.0f / 30.0f, health);
        f32 speed = items::moveSpeedScale(fx);
        benchmark::DoNotOptimize(step);
        benchmark::DoNotOptimize(speed);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_EffectsStep);

// A brewing stand mid-brew, stepped every tick.
void BM_BrewingStep(benchmark::State& state) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    items::Content c;
    const std::string text = R"(
[item water_bottle]
kind = consumable
[item swiftness_potion]
kind = consumable
[item feather]
kind = material
[item brimstone_dust]
kind = material
[brew]
water_bottle + feather = swiftness_potion
[brewing]
fuel = brimstone_dust 20
)";
    items::loadContent(text, r, c);
    items::BrewingState stand;
    const items::ItemId water = *c.items.find("water_bottle");
    for (u32 i = 0; i < items::kBrewBottles; ++i)
        stand.slots[i] = {water, 1, 0, 0};
    stand.slots[items::kBrewIngredient] = {*c.items.find("feather"), 64, 0, 0};
    stand.fuel = 60000;
    for (auto _ : state) {
        items::stepBrewing(c, stand, 1.0f / 30.0f, 1e9f); // never finishes: the hot path is the check
        benchmark::DoNotOptimize(stand.brewSeconds);
    }
    state.SetItemsProcessed(state.iterations());
}
BENCHMARK(BM_BrewingStep);

} // namespace
