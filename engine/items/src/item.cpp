#include "dc/items/item.hpp"

#include <algorithm>
#include <cctype>

namespace dc::items {

bool ItemDesc::hasTag(std::string_view tag) const {
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

ItemRegistry::ItemRegistry() {
    ItemDesc none;
    none.name = "none";
    none.displayName = "Nothing";
    none.maxStack = 0;
    m_items.push_back(std::move(none));
    m_byName.emplace("none", kNoItem);
}

ItemId ItemRegistry::add(ItemDesc desc) {
    if (desc.name.empty() || m_byName.contains(desc.name) || m_items.size() >= 0xFFFF)
        return kNoItem;
    if (desc.displayName.empty())
        desc.displayName = defaultDisplayName(desc.name);
    desc.maxStack = std::max<u16>(desc.maxStack, 1);
    const ItemId id = static_cast<ItemId>(m_items.size());
    m_byName.emplace(desc.name, id);
    if (desc.block != world::kInvalidBlock && desc.block != world::kAir)
        m_byBlock.try_emplace(desc.block, id);
    m_items.push_back(std::move(desc));
    return id;
}

std::optional<ItemId> ItemRegistry::find(std::string_view name) const {
    auto it = m_byName.find(std::string(name));
    if (it == m_byName.end())
        return std::nullopt;
    return it->second;
}

ItemId ItemRegistry::itemForBlock(world::BlockId block) const {
    auto it = m_byBlock.find(block);
    return it == m_byBlock.end() ? kNoItem : it->second;
}

void ItemRegistry::setDrop(world::BlockId block, ItemStack drop) {
    m_drops[block] = drop;
}

ItemStack ItemRegistry::dropFor(world::BlockId block) const {
    auto it = m_drops.find(block);
    if (it != m_drops.end())
        return it->second;
    const ItemId item = itemForBlock(block);
    return item == kNoItem ? ItemStack{} : ItemStack{item, 1, 0};
}

std::string ItemRegistry::defaultDisplayName(std::string_view name) {
    std::string out(name);
    for (char& c : out)
        if (c == '_')
            c = ' ';
    if (!out.empty())
        out[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(out[0])));
    return out;
}

} // namespace dc::items
