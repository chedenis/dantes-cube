#include "structure_blocks.hpp"

#include <string>

#include "dc/world/doors.hpp"

namespace dc::game {

StructureBlocks registerStructureBlocks(world::BlockRegistry& r) {
    StructureBlocks s;
    // Cage bars on every side; the swirl inside shows what it makes.
    for (const char* creature : {"gloomling", "bone_knight", "ash_imp"}) {
        const std::string name = std::string("spawner_") + creature;
        world::BlockDesc d = world::BlockDesc::uniform(name, name);
        d.faceTextures[static_cast<u8>(world::Face::PosY)] = "spawner_top";
        d.faceTextures[static_cast<u8>(world::Face::NegY)] = "spawner_top";
        d.hardness = 7.5f; // Minecraft 5 x 1.5 (docs/gameplay-plan.md)
        d.opaque = true;
        const world::BlockId id = r.add(d);
        if (id != world::kInvalidBlock)
            s.spawners.push_back(id);
    }
    return s;
}

DoorBlocks registerDoorBlocks(world::BlockRegistry& r) {
    DoorBlocks d;
    d.oak = world::addDoorFamily(r, "oak_door", "door_bottom", "door_top", 4.5f); // Minecraft 3 x 1.5
    return d;
}

} // namespace dc::game
