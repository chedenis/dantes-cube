#pragma once
// Where villagers live. The engine knows nothing about towns; the game adapts
// its town generator (game/content/towns) to this interface and hands it to
// the Sim through SimConfig::settlements. Must be pure and thread-safe like a
// worldgen FeaturePass: the same seed and position always give the same towns,
// whether or not their chunks are loaded.

#include <vector>

#include "dc/core/types.hpp"

namespace dc::creatures {

// Bed: where a household sleeps (inside a house); villagers sleep in the bed
// nearest their Door at night.
enum class PoiKind : u8 { Well, Market, Door, Church, Bench, Lantern, Other, Bed };

struct SettlementPoi {
    ivec3 pos{0};  // the air voxel to stand in
    PoiKind kind = PoiKind::Other;
};

struct Settlement {
    ivec3 centre{0}; // plaza ground block; also the settlement's identity
    i32 radius = 24; // metres; villagers stay inside
    std::vector<SettlementPoi> pois; // a Door is one house's front door: one villager's home
};

class SettlementSource {
public:
    virtual ~SettlementSource() = default;
    // Settlements whose centre lies within `radius` metres (XZ) of `xz`.
    virtual std::vector<Settlement> settlementsNear(ivec2 xz, i32 radius) const = 0;
};

} // namespace dc::creatures
