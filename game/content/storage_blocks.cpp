#include "storage_blocks.hpp"

#include <string>

namespace dc::game {

StorageBlocks registerStorageBlocks(world::BlockRegistry& r) {
    using world::BlockDesc;
    using world::Face;
    StorageBlocks s;
    auto setFaces = [](BlockDesc& d, const std::string& side, const std::string& top, const std::string& bottom) {
        for (std::string& t : d.faceTextures)
            t = side;
        d.faceTextures[static_cast<u8>(Face::PosY)] = top;
        d.faceTextures[static_cast<u8>(Face::NegY)] = bottom;
    };

    // Chest: a full block (doubles up with a chest beside it when opened).
    {
        BlockDesc d;
        d.name = "chest";
        d.hardness = 3.75f; // Minecraft 2.5 x 1.5 (docs/gameplay-plan.md)
        d.opaque = true;
        setFaces(d, "chest_side", "chest_top", "chest_top");
        s.chest = r.add(d);
    }

    // Beds: one block, half height, slept in from any side.
    for (const char* colour : {"red", "blue", "white"}) {
        BlockDesc d;
        d.name = std::string("bed_") + colour;
        d.shape = world::BlockShape::Slab;
        d.opaque = false;
        d.hardness = 0.3f; // Minecraft 0.2 x 1.5
        setFaces(d, d.name + "_side", d.name + "_top", "oak_planks");
        const world::BlockId id = r.add(d);
        if (id != world::kInvalidBlock)
            s.beds.push_back(id);
    }

    // Carpets: a 1/8 m layer of cloth.
    for (const char* colour : {"red", "blue", "white"}) {
        BlockDesc d = BlockDesc::uniform(std::string("carpet_") + colour, std::string("cloth_") + colour);
        d.shape = world::BlockShape::Carpet;
        d.opaque = false;
        d.hardness = 0.15f; // Minecraft 0.1 x 1.5
        const world::BlockId id = r.add(d);
        if (id != world::kInvalidBlock)
            s.carpets.push_back(id);
    }

    // Paintings: a thin panel on the wall behind (the ladder's shape, not
    // climbable). Registered like a ladder family so placement picks the
    // facing out of the clicked wall: <name>, <name>_east, _south, _west.
    for (const char* scene : {"meadow", "sea", "peaks", "sunset"}) {
        const std::string name = std::string("painting_") + scene;
        world::BlockId family = world::kInvalidBlock;
        static constexpr const char* kSuffix[world::kFacingCount] = {"", "_east", "_south", "_west"};
        for (u32 f = 0; f < world::kFacingCount; ++f) {
            BlockDesc d = BlockDesc::uniform(name + kSuffix[f], name);
            d.shape = world::BlockShape::Ladder;
            d.facing = static_cast<world::Facing>(f);
            d.solid = false;
            d.opaque = false;
            d.hardness = 0.15f;
            if (f > 0)
                d.family = name;
            const world::BlockId id = r.add(d);
            if (f == 0)
                family = id;
        }
        if (family != world::kInvalidBlock)
            s.paintings.push_back(family);
    }
    return s;
}

} // namespace dc::game
