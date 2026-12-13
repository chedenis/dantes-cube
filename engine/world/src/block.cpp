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
    BlockInfo info;
    info.name = desc.name;
    info.solid = desc.solid;
    info.opaque = desc.opaque;
    info.hardness = desc.hardness;
    info.lightEmission = desc.lightEmission;
    info.fluid = desc.fluid;
    info.fluidLevel = desc.fluid == Fluid::None ? u8{0} : desc.fluidLevel;
    info.fluidSource = desc.fluid != Fluid::None && desc.fluidSource;
    for (u32 f = 0; f < kFaceCount; ++f)
        info.faceTexture[f] = internTexture(desc.faceTextures[f].empty() ? desc.name : desc.faceTextures[f]);
    const auto id = static_cast<BlockId>(m_blocks.size());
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
    b.stone = r.add(BlockDesc::uniform("stone", "stone"));
    b.dirt = r.add(BlockDesc::uniform("dirt", "dirt"));

    BlockDesc grass;
    grass.name = "grass";
    grass.faceTextures = {"grass_side", "grass_side", "grass_top", "dirt", "grass_side", "grass_side"};
    b.grass = r.add(grass);

    b.sand = r.add(BlockDesc::uniform("sand", "sand"));

    BlockDesc hell = BlockDesc::uniform("hellrock", "hellrock");
    hell.hardness = 3.0f;
    hell.lightEmission = 2;
    b.hellrock = r.add(hell);
    return b;
}

} // namespace dc::world
