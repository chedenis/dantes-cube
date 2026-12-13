#pragma once
// Keeps trees off the ground that TownPass terraforms. Nature runs before
// towns (towns clear the air above their discs), so without this a tree near a
// town is left floating when the hill under it is lowered. See docs/crafting.md.

#include <algorithm>
#include <memory>
#include <vector>

#include "nature_features.hpp"
#include "towns.hpp"

namespace dc::game {

inline ReservedGround townReservedGround(std::shared_ptr<const TownPass> towns) {
    return [towns = std::move(towns)](const worldgen::Generator& g, ivec2 lo, ivec2 hi) {
        std::vector<ivec3> discs;
        const i32 reach = std::max(hi.x - lo.x, hi.y - lo.y) + 256;
        for (const TownInfo& t : towns->townsNear(g, (lo + hi) / 2, reach))
            discs.emplace_back(t.centre.x, t.centre.z, t.radius + t.blend + 1);
        return discs;
    };
}

} // namespace dc::game
