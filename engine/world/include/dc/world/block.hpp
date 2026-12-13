#pragma once
// Block registry (frozen interface). Every block type has a numeric BlockId;
// id 0 is always air. Each of the six faces names a texture; the registry
// assigns texture layers so the renderer can build one texture array.

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/coords.hpp"

namespace dc::world {

using BlockId = u16;
using TextureId = u16; // layer in the renderer's block texture array

inline constexpr BlockId kAir = 0;
inline constexpr BlockId kInvalidBlock = 0xFFFF;

struct BlockDesc {
    std::string name;        // unique, e.g. "stone", "hell_brimstone"
    bool solid = true;       // collides with players
    bool opaque = true;      // hides neighbouring faces, blocks light
    f32 hardness = 1.0f;     // seconds to break by hand; < 0 = unbreakable
    u8 lightEmission = 0;    // 0..15
    // Texture file stem per face, indexed by Face (PosX, NegX, PosY, NegY, PosZ, NegZ).
    // Example: grass = { "grass_side" x4, top "grass_top", bottom "dirt" }.
    std::array<std::string, kFaceCount> faceTextures;

    // Same texture on every face.
    static BlockDesc uniform(std::string name, std::string texture);
};

struct BlockInfo {
    std::string name;
    bool solid = false;
    bool opaque = false;
    f32 hardness = 0.0f;
    u8 lightEmission = 0;
    std::array<TextureId, kFaceCount> faceTexture{};
};

class BlockRegistry {
public:
    BlockRegistry(); // registers air as id 0

    // Returns the new id, or kInvalidBlock if the name is already taken.
    BlockId add(const BlockDesc& desc);

    const BlockInfo& info(BlockId id) const { return m_blocks[id]; }
    bool isOpaque(BlockId id) const { return m_blocks[id].opaque; }
    bool isSolid(BlockId id) const { return m_blocks[id].solid; }
    TextureId texture(BlockId id, Face f) const { return m_blocks[id].faceTexture[static_cast<u8>(f)]; }

    std::optional<BlockId> find(std::string_view name) const;
    usize size() const { return m_blocks.size(); }

    // Texture stems in layer order; the renderer loads "<stem>.png" for each.
    std::span<const std::string> textureNames() const { return m_textures; }

private:
    TextureId internTexture(const std::string& stem);

    std::vector<BlockInfo> m_blocks;
    std::vector<std::string> m_textures;
    std::unordered_map<std::string, BlockId> m_byName;
    std::unordered_map<std::string, TextureId> m_textureByName;
};

// The base block set every module may rely on in tests and stubs. Game content
// adds more blocks after these; it never renumbers them.
struct CoreBlocks {
    BlockId air = kAir;
    BlockId stone = kInvalidBlock;
    BlockId dirt = kInvalidBlock;
    BlockId grass = kInvalidBlock;
    BlockId sand = kInvalidBlock;
    BlockId hellrock = kInvalidBlock; // deep "hell" strata
};

CoreBlocks registerCoreBlocks(BlockRegistry& registry);

} // namespace dc::world
