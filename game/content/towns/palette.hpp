#pragma once
#include "structure.hpp"
#include "towns.hpp"

namespace dc::game::towns {
TownPalette makeTownPalette(const world::BlockRegistry& registry, TownStyle style);
} // namespace dc::game::towns
