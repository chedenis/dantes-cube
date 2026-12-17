#include "dc/world/block.hpp"

namespace dc::world {

BlockDesc BlockDesc::uniform(std::string name, std::string texture) {
    BlockDesc d;
    d.name = std::move(name);
    d.faceTextures.fill(texture);
    return d;
}

BlockRegistry::BlockRegistry() {
    BlockInfo air;
    air.name = "air";
    m_blocks.push_back(air);
    m_byName.emplace("air", kAir);
}

TextureId BlockRegistry::internTexture(const std::string& stem) {
    if (auto it = m_textureByName.find(stem); it != m_textureByName.end())
        return it->second;
    const auto id = static_cast<TextureId>(m_textures.size());
    m_textures.push_back(stem);
    m_textureByName.emplace(stem, id);
    return id;
}

BlockId BlockRegistry::add(const BlockDesc& desc) {
    if (desc.name.empty() || m_byName.contains(desc.name) || m_blocks.size() >= kInvalidBlock)
        return kInvalidBlock;
    const auto id = static_cast<BlockId>(m_blocks.size());
    BlockId family = id;
    if (!desc.family.empty() && desc.family != desc.name) {
        const auto f = find(desc.family);
        if (!f)
            return kInvalidBlock;
        family = *f;
    }
    BlockInfo info;
    info.name = desc.name;
    info.solid = desc.solid;
    // Only full cubes hide their neighbours' faces; shapes leave gaps.
    info.opaque = desc.opaque && desc.shape == BlockShape::Cube;
    info.shape = desc.shape;
    info.facing = desc.facing;
    info.top = desc.top;
    info.pitch = desc.pitch;
    info.climbable = desc.climbable;
    info.cutout = desc.cutout;
    info.family = family;
    info.hardness = desc.hardness;
    info.lightEmission = desc.lightEmission;
    info.fluid = desc.fluid;
    info.fluidLevel = desc.fluid == Fluid::None ? u8{0} : desc.fluidLevel;
    info.fluidSource = desc.fluid != Fluid::None && desc.fluidSource;
    for (u32 f = 0; f < kFaceCount; ++f)
        info.faceTexture[f] = internTexture(desc.faceTextures[f].empty() ? desc.name : desc.faceTextures[f]);
    m_blocks.push_back(std::move(info));
    m_byName.emplace(desc.name, id);
    return id;
}

std::optional<BlockId> BlockRegistry::find(std::string_view name) const {
    if (auto it = m_byName.find(std::string(name)); it != m_byName.end())
        return it->second;
    return std::nullopt;
}

CoreBlocks registerCoreBlocks(BlockRegistry& r) {
    CoreBlocks b;
    // Hardness = seconds to break by hand (docs/gameplay-plan.md, "Block hardness").
    BlockDesc stone = BlockDesc::uniform("stone", "stone");
    stone.hardness = 2.25f;
    b.stone = r.add(stone);
    BlockDesc dirt = BlockDesc::uniform("dirt", "dirt");
    dirt.hardness = 0.75f;
    b.dirt = r.add(dirt);

    BlockDesc grass;
    grass.name = "grass";
    grass.faceTextures = {"grass_side", "grass_side", "grass_top", "dirt", "grass_side", "grass_side"};
    grass.hardness = 0.9f;
    b.grass = r.add(grass);

    BlockDesc sand = BlockDesc::uniform("sand", "sand");
    sand.hardness = 0.75f;
    b.sand = r.add(sand);

    BlockDesc hell = BlockDesc::uniform("hellrock", "hellrock");
    hell.hardness = 3.0f;
    hell.lightEmission = 2;
    b.hellrock = r.add(hell);
    return b;
}

} // namespace dc::world
