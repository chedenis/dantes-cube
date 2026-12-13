#include "dc/creatures/medium.hpp"

#include <string_view>

namespace dc::creatures {
namespace {

bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

} // namespace

MediumTable::MediumTable(const world::BlockRegistry& registry) {
    m_medium.resize(registry.size(), Medium::Air);
    m_reef.resize(registry.size(), 0);
    for (world::BlockId id = 0; id < registry.size(); ++id) {
        const world::BlockInfo& info = registry.info(id);
        const std::string_view name = info.name;
        Medium m = info.solid ? Medium::Solid : Medium::Air;
        if (name == "water" || startsWith(name, "water_") || name == "seaweed" || name == "kelp" ||
            startsWith(name, "coral_fan"))
            m = Medium::Water;
        else if (name == "lava" || startsWith(name, "lava_"))
            m = Medium::Lava;
        m_medium[id] = m;
        if (name.find("coral") != std::string_view::npos || name.find("seaweed") != std::string_view::npos ||
            name.find("kelp") != std::string_view::npos)
            m_reef[id] = 1;
    }
}

Medium MediumTable::at(const world::World& world, ivec3 voxel) const {
    if (!world.hasChunk(world::chunkOf(voxel)))
        return Medium::Solid;
    return of(world.getBlock(voxel));
}

} // namespace dc::creatures
