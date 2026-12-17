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

// Geometry of a block inside its voxel. Cube blocks go through the greedy
// mesher; every other shape is meshed and collided per voxel from the boxes in
// dc/world/shapes.hpp. Non-cube shapes never count as opaque.
enum class BlockShape : u8 {
    Cube = 0,
    Slab,   // half block; `top` = upper half
    Stairs, // slab plus a half-height step on the `facing` side; `top` = upside down
    Ladder, // thin panel against the wall behind it; climbable
    Fence,  // centre post, rails join neighbouring fences and solid cubes
    Cross,  // two crossed cutout quads (tall grass, flowers); no collision
    // Signs (dc/world/signs.hpp): never solid, text drawn on the `facing` side.
    Sign,     // standing: a board on a post; the text faces `facing`
    WallSign, // a board hung on the wall behind it, like a ladder; the text faces `facing`
    Carpet,   // a 1/8 m layer on the floor; walked over, no orientation
    // Circuits (dc/world/circuits.hpp). For Lever, Button and Plate, `top`
    // means switched on / pressed.
    Wire,       // flat strips on the floor joining neighbours (links: WireLink bits); no collision
    Lever,      // floor lever; the handle leans toward `facing` when on
    Button,     // small floor button; lower when pressed
    Plate,      // pressure plate: a thin slab inset from the voxel edges; walked over
    LogicAnd,   // logic block, AND mode: a flat-backed "D" body pointing its output at `facing`
    LogicOr,    // logic block, OR mode: a notched-back, pointed body
    LogicNot,   // logic block, NOT mode: a triangle with a round tip
    PistonBase, // extended piston: the base with its front quarter open toward `facing` / `pitch`
    PistonHead, // piston head: a plate on a rod, pushed out of the base toward `facing` / `pitch`
    Hopper,     // a funnel: wide bowl on top, spout down (pitch -1) or toward `facing`
};

// Horizontal orientation. Stairs ascend toward `facing`; a ladder's or a
// sign's front faces `facing` (a ladder or wall sign hangs on the wall on the
// opposite side).
enum class Facing : u8 { North = 0 /* -Z */, East /* +X */, South /* +Z */, West /* -X */ };
inline constexpr u32 kFacingCount = 4;

// Liquids. Each fluid level is its own BlockId (see dc/world/fluid.hpp), so
// chunk data, saves and replication carry fluid levels with no extra storage.
// Fluid blocks are non-solid and drawn by the mesher's translucent pass.
enum class Fluid : u8 { None = 0, Water, Lava };

// Fluid levels: 1..7 flowing (higher = closer to its source), 8 = full
// (a source, or fluid falling down a column).
inline constexpr u8 kFluidFull = 8;

struct BlockDesc {
    std::string name;        // unique, e.g. "stone", "hell_brimstone"
    bool solid = true;       // collides with players
    bool opaque = true;      // hides neighbouring faces, blocks light
    f32 hardness = 1.0f;     // seconds to break by hand; < 0 = unbreakable
    u8 lightEmission = 0;    // 0..15
    // Texture file stem per face, indexed by Face (PosX, NegX, PosY, NegY, PosZ, NegZ).
    // Example: grass = { "grass_side" x4, top "grass_top", bottom "dirt" }.
    std::array<std::string, kFaceCount> faceTextures;

    BlockShape shape = BlockShape::Cube;
    Facing facing = Facing::North;
    bool top = false;       // slabs and stairs: upper half / upside down
    // Six-way blocks (pistons, hoppers): +1 points up, -1 points down, 0 points
    // along `facing`.
    i8 pitch = 0;
    bool climbable = false; // ladders: players inside the voxel climb instead of falling
    bool cutout = false;    // texture alpha < 0.5 is a hole (plants, ladders, leaves)
    // Name of the block this one is an orientation variant of (the item players
    // hold and get back when breaking it). Empty = its own family.
    std::string family;

    // Liquid this block holds. Plants that grow underwater (seaweed, coral
    // fans) are waterlogged: fluid = Water, fluidLevel = kFluidFull, fluidSource,
    // with their own shape; players swim in them and breaking one leaves water.
    Fluid fluid = Fluid::None;
    u8 fluidLevel = 0;        // 0 when fluid == None
    bool fluidSource = false; // sources never drain; flowing levels do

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
    BlockShape shape = BlockShape::Cube;
    Facing facing = Facing::North;
    bool top = false;
    i8 pitch = 0;
    bool climbable = false;
    bool cutout = false;
    BlockId family = kAir; // own id unless this is an orientation variant
    Fluid fluid = Fluid::None;
    u8 fluidLevel = 0;
    bool fluidSource = false;
};

class BlockRegistry {
public:
    BlockRegistry(); // registers air as id 0

    // Returns the new id, or kInvalidBlock if the name is already taken or
    // desc.family names a block that does not exist yet.
    BlockId add(const BlockDesc& desc);

    const BlockInfo& info(BlockId id) const { return m_blocks[id]; }
    bool isOpaque(BlockId id) const { return m_blocks[id].opaque; }
    bool isSolid(BlockId id) const { return m_blocks[id].solid; }
    BlockShape shape(BlockId id) const { return m_blocks[id].shape; }
    Fluid fluid(BlockId id) const { return m_blocks[id].fluid; }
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
