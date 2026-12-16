#pragma once
// Doors (frozen interface; docs/doors.md). A door is two blocks tall and
// either closed or open. Each door kind registers sixteen ids in one run,
// all thin panels (BlockShape::Ladder, not climbable, cutout):
//
//   <name>            closed bottom, facings N E S W   (the item, the family)
//   <name>_top        closed top
//   <name>_open       open bottom
//   <name>_open_top   open top
//
// A door is indexed by its CLOSED facing: the closed panel hangs on the side
// of the voxel opposite that facing (like a ladder) and is solid; opening
// swings it a quarter turn onto the side opposite the next facing clockwise
// (closed North -> open panel on the West side) and it stops being solid.
// Using either half (right-click) toggles both; placing the item sets the top
// half above; breaking either half removes the other. The sim does all three.

#include <optional>
#include <string_view>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::world {

// Registers a door kind's sixteen ids (see above) with the given face
// textures and hardness. Returns the closed bottom family id, or
// kInvalidBlock if `name` is taken.
BlockId addDoorFamily(BlockRegistry& registry, std::string_view name, std::string_view bottomTexture,
                      std::string_view topTexture, f32 hardness);

struct DoorPart {
    BlockId door = kInvalidBlock;      // the closed bottom family: the door kind
    Facing facing = Facing::North;     // closed facing
    bool top = false;
    bool open = false;
};

// Every door kind in a registry, found by the layout addDoorFamily makes.
class DoorTable {
public:
    DoorTable() = default;
    explicit DoorTable(const BlockRegistry& registry);

    bool isDoor(BlockId id) const { return part(id).has_value(); }
    std::optional<DoorPart> part(BlockId id) const;
    // The id of that part of a door kind (kInvalidBlock for a kind that is not a door).
    BlockId variant(BlockId door, Facing closedFacing, bool top, bool open) const;
    // The same half in the other state, and the other half in the same state.
    BlockId toggled(BlockId id) const;
    BlockId partner(BlockId id) const;
    // Offset from a door half to its other half: +1 or -1 in y (0 for non-doors).
    i32 partnerDy(BlockId id) const;

    const std::vector<BlockId>& kinds() const { return m_kinds; }

private:
    std::vector<BlockId> m_kinds; // closed bottom family of each kind (each the first of 16 ids)
};

} // namespace dc::world
