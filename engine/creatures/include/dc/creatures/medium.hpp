#pragma once
// What a voxel is to a creature: air to walk or fly through, water or lava to
// swim in, or solid ground. Built once per BlockRegistry.

#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/world.hpp"

namespace dc::creatures {

enum class Medium : u8 { Air = 0, Water, Lava, Solid };

class MediumTable {
public:
    // Classifies every registered block. Fluids are recognised by name until
    // world::BlockInfo carries a fluid field: "water", "water_*", "seaweed" and
    // "coral_fan_*" (waterlogged plants) are water; "lava" and "lava_*" are lava.
    // Other non-solid blocks (flowers, ladders) are air.
    explicit MediumTable(const world::BlockRegistry& registry);

    Medium of(world::BlockId id) const { return id < m_medium.size() ? m_medium[id] : Medium::Solid; }
    // Coral, seaweed and kelp: reef fish like to stay near them.
    bool isReef(world::BlockId id) const { return id < m_reef.size() && m_reef[id] != 0; }

    // Unloaded chunks read as Solid, so nothing wanders into ungenerated space.
    Medium at(const world::World& world, ivec3 voxel) const;

private:
    std::vector<Medium> m_medium;
    std::vector<u8> m_reef;
};

} // namespace dc::creatures
