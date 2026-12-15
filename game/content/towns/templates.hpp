#pragma once
// Structure templates for towns. Every template is built from roles (see
// structure.hpp) and faces south: its entrance is on the +Z side, and its anchor
// (template origin) is the ground cell just outside that entrance.

#include <string>
#include <vector>

#include "structure.hpp"
#include "towns.hpp"

namespace dc::game::towns {

struct TemplatePoi {
    ivec3 pos{0}; // template coordinates of the air cell to stand in
    PoiKind kind = PoiKind::Door;
};

struct Template {
    Structure structure;
    std::vector<TemplatePoi> pois;
    ivec3 cellarEntrance{0}; // template coordinates (churches only)
    ivec3 cryptGate{0};
    // Shops: a standing sign (template coordinates, facing the front) with the trade on it.
    bool hasSign = false;
    ivec3 sign{0};
    std::string signTitle;
};

struct HouseSpec {
    i32 width = 7;  // along the front (X)
    i32 depth = 6;  // front to back (Z)
    i32 floors = 1;
    bool tavern = false;
    bool chimney = false;
    bool altRoof = false; // the style's second roof material
    u64 seed = 0;   // window rhythm, props
};

Template buildHouse(const HouseSpec& spec);
Template buildChurch(bool tower, u64 seed); // church with bell tower, or a small chapel; both have the crypt
Template buildWell();
Template buildStall(u64 seed);
// A market shop (trading, docs/trading.md): posts and an awning, the trade's
// workstation at the back, a counter at the front with the shopkeeper's spot
// between them, and a sign on the awning naming the trade.
Template buildShop(Role trade, u64 seed);
// Shop sign title for a workstation role ("Smith" for a furnace); empty if none.
const char* shopTitle(Role trade);
Template buildLampPost();
Template buildBench();
Template buildGarden(i32 width, i32 depth, u64 seed);
Template buildTree(u64 seed); // trunk at the anchor

} // namespace dc::game::towns
