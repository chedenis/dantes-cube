// The recipe book is rebuilt every frame while the inventory screen is open
// (every recipe's state against the inventory, grouped and sorted), so it has
// to stay well under a millisecond with the full content file.

#include <benchmark/benchmark.h>

#include "blocks.hpp"
#include "dc/items/inventory.hpp"
#include "item_content.hpp"
#include "recipe_book.hpp"

using namespace dc;

namespace {

void BM_RecipeBookBuild(benchmark::State& state) {
    world::BlockRegistry registry;
    game::registerGameBlocks(registry);
    const auto content = game::loadGameContent(registry, DC_CONTENT_FILE);
    items::Inventory inv;
    for (const char* name : {"oak_log", "oak_planks", "stick", "cobblestone", "iron_ingot", "coal", "wheat", "string"})
        if (const auto id = content->items.find(name))
            inv.add(content->items, {*id, 32, 0});
    game::RecipeBookQuery q;
    q.search = state.range(0) != 0 ? "o" : "";
    for (auto _ : state) {
        auto book = game::buildRecipeBook(*content, inv, q, [](world::BlockId) { return false; });
        benchmark::DoNotOptimize(book.data());
    }
    state.SetLabel(q.search.empty() ? "all recipes" : "searching");
}
BENCHMARK(BM_RecipeBookBuild)->Arg(0)->Arg(1)->Unit(benchmark::kMicrosecond);

} // namespace
