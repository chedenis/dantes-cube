#include "structure_blocks.hpp"

#include <string>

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

ShipwreckBlocks registerShipwreckBlocks(world::BlockRegistry& r) {
    ShipwreckBlocks s;
    auto family = [&](const std::string& name, const char* texture) {
        static constexpr const char* kSuffix[world::kFacingCount] = {"", "_east", "_south", "_west"};
        world::BlockId first = world::kInvalidBlock;
        for (u32 f = 0; f < world::kFacingCount; ++f) {
            world::BlockDesc d = world::BlockDesc::uniform(name + kSuffix[f], texture);
            d.shape = world::BlockShape::Ladder;
            d.facing = static_cast<world::Facing>(f);
            d.climbable = false;
            d.solid = false;
            d.opaque = false;
            d.hardness = 4.5f; // Minecraft wooden door 3 x 1.5
            if (f > 0)
                d.family = name;
            const world::BlockId id = r.add(d);
            if (f == 0)
                first = id;
        }
        return first;
    };
    s.door = family("ship_door", "door_bottom");
    s.doorTop = family("ship_door_top", "door_top");
    return s;
}

} // namespace dc::game
