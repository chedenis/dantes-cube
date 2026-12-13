#include "dc/creatures/catalog.hpp"

namespace dc::creatures {

Catalog::Catalog() {
    ArchetypeDesc none;
    none.name = "<none>";
    none.kind = net::EntityKind::Player;
    m_archetypes.push_back(std::move(none));
}

ArchetypeId Catalog::add(ArchetypeDesc desc) {
    if (find(desc.name) || m_archetypes.size() >= 0xFFFF)
        return kNoArchetype;
    m_archetypes.push_back(std::move(desc));
    return static_cast<ArchetypeId>(m_archetypes.size() - 1);
}

std::optional<ArchetypeId> Catalog::find(std::string_view name) const {
    for (usize i = 1; i < m_archetypes.size(); ++i)
        if (m_archetypes[i].name == name)
            return static_cast<ArchetypeId>(i);
    return std::nullopt;
}

const Catalog& defaultCatalog() {
    static const Catalog catalog = [] {
        Catalog c;
        registerDefaultCreatures(c);
        return c;
    }();
    return catalog;
}

} // namespace dc::creatures
