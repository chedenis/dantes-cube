#include "item_content.hpp"

#include "dc/core/file.hpp"
#include "dc/core/log.hpp"

namespace dc::game {

items::BlockFamilyFn blockFamily(const world::BlockRegistry& registry) {
    // Shaped-block variants (stairs facing east, top slabs, ...) map back to
    // their plain block: that is the item players hold, drop and craft.
    return [&registry](world::BlockId id) { return id < registry.size() ? registry.info(id).family : id; };
}

std::filesystem::path defaultContentPath() {
    return fs::executableDir() / "assets" / "data" / "content.dcc";
}

std::shared_ptr<const items::Content> loadGameContent(const world::BlockRegistry& registry,
                                                      const std::filesystem::path& path) {
    auto content = std::make_shared<items::Content>();
    const items::ContentLoadResult r = items::loadContentFile(path.string(), registry, *content, blockFamily(registry));
    for (const std::string& w : r.warnings)
        DC_LOG_DEBUG("content: {}: {}", path.filename().string(), w);
    for (const std::string& e : r.errors)
        DC_LOG_ERROR("content: {}: {}", path.string(), e);
    if (!r.ok())
        return nullptr;
    DC_LOG_INFO("content: {} items, {} recipes ({} entries skipped for blocks not in this build)",
                content->items.size() - 1, content->recipes.size(), r.warnings.size());
    return content;
}

std::filesystem::path defaultAdvancementsPath() {
    return fs::executableDir() / "assets" / "data" / "advancements.dca";
}

std::shared_ptr<const items::AdvancementBook> loadGameAdvancements(const std::filesystem::path& path) {
    const std::optional<std::string> text = fs::readText(path);
    if (!text) {
        DC_LOG_WARN("advancements: cannot read {}; playing without advancements", path.string());
        return nullptr;
    }
    auto book = std::make_shared<items::AdvancementBook>();
    const items::AdvancementLoadResult r = items::parseAdvancements(*text, *book);
    for (const std::string& e : r.errors)
        DC_LOG_ERROR("advancements: {}: {}", path.string(), e);
    if (!r.ok())
        return nullptr;
    DC_LOG_INFO("advancements: {} loaded", book->size());
    return book;
}

} // namespace dc::game
