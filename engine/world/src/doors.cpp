#include "dc/world/doors.hpp"

// Stub: the header lands first (frozen interface); docs/doors.md.
namespace dc::world {

BlockId addDoorFamily(BlockRegistry&, std::string_view, std::string_view, std::string_view, f32) {
    return kInvalidBlock; // TODO(doors): register the sixteen ids
}

DoorTable::DoorTable(const BlockRegistry&) {}
std::optional<DoorPart> DoorTable::part(BlockId) const { return std::nullopt; }
BlockId DoorTable::variant(BlockId, Facing, bool, bool) const { return kInvalidBlock; }
BlockId DoorTable::toggled(BlockId) const { return kInvalidBlock; }
BlockId DoorTable::partner(BlockId) const { return kInvalidBlock; }
i32 DoorTable::partnerDy(BlockId) const { return 0; }

} // namespace dc::world
