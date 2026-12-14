#include "sign_blocks.hpp"

#include "dc/world/shapes.hpp"

namespace dc::game {

SignBlocks registerSignBlocks(world::BlockRegistry& r) {
    SignBlocks s;
    auto sign = [&](const char* name, const char* planks) -> world::BlockId {
        const auto base = r.find(planks);
        if (!base)
            return world::kInvalidBlock;
        world::BlockDesc d = world::BlockDesc::uniform(name, std::string(r.textureNames()[r.texture(*base, world::Face::PosX)]));
        d.shape = world::BlockShape::Sign;
        d.hardness = 1.5f; // Minecraft 1.0 x 1.5 (docs/gameplay-plan.md)
        const world::BlockId id = world::addShapedFamily(r, d);
        if (id != world::kInvalidBlock)
            s.all.push_back(id);
        return id;
    };
    s.oak = sign("oak_sign", "oak_planks");
    s.pine = sign("pine_sign", "pine_planks");
    s.birch = sign("birch_sign", "birch_planks");
    s.blackwood = sign("blackwood_sign", "blackwood_planks");
    return s;
}

} // namespace dc::game
