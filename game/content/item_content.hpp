#pragma once
// Loads the game's item content (game/assets/data/content.dcc) against the
// registered blocks. Client and server load the same file, so item and recipe
// numbers agree; the server's hash is checked when a client joins.
#include <filesystem>
#include <memory>

#include "dc/items/content.hpp"
#include "dc/items/progress.hpp"
#include "dc/world/block.hpp"

namespace dc::game {

// The block players hold and get back for a placed variant.
items::BlockFamilyFn blockFamily(const world::BlockRegistry& registry);

// Where the content file is installed: <exe dir>/assets/data/content.dcc.
std::filesystem::path defaultContentPath();

// Logs warnings (names not registered yet) and errors; returns null on errors.
std::shared_ptr<const items::Content> loadGameContent(const world::BlockRegistry& registry,
                                                      const std::filesystem::path& path = defaultContentPath());

// Advancements (game/assets/data/advancements.dca, dc/items/progress.hpp):
// <exe dir>/assets/data/advancements.dca. Null (logged) when the file is
// missing or has errors; the game then plays without advancements.
std::filesystem::path defaultAdvancementsPath();
std::shared_ptr<const items::AdvancementBook> loadGameAdvancements(
    const std::filesystem::path& path = defaultAdvancementsPath());

} // namespace dc::game
