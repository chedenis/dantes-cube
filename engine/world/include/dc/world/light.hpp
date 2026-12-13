#pragma once
// Voxel light (frozen interface): sky light and block light, 0..15 each.
//
// Light is derived data: a pure function of the blocks around a chunk, so it is
// never saved or replicated; clients compute it while meshing.
//
// Rules (Minecraft-like, so players' intuitions hold):
// * Opaque blocks (BlockInfo::opaque) stop light and hold none themselves.
// * Sky light: a column with nothing opaque above it is 15 all the way down to
//   its first opaque block; from there it spreads to neighbours losing 1 per step.
// * Block light: a block with lightEmission e is a source of level e (opaque or
//   not); light spreads to non-opaque neighbours losing 1 per step.
//
// Exactness: a voxel's light depends only on blocks within 15 voxels, plus
// whether each column above that range is open to the sky. LightRegion holds a
// chunk with a 16-voxel margin and those column flags, so light computed from
// it for the chunk's 34^3 meshing neighbourhood equals light computed from the
// whole world.

#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"
#include "dc/world/coords.hpp"

namespace dc::world {

class World;

inline constexpr u8 kMaxLight = 15;

constexpr u8 packLight(u32 sky, u32 block) { return static_cast<u8>(((sky & 15u) << 4) | (block & 15u)); }
constexpr u32 skyLightOf(u8 packed) { return packed >> 4; }
constexpr u32 blockLightOf(u8 packed) { return packed & 15u; }

// Blocks of a chunk plus a 16-voxel margin (64^3), and per-column sky access.
struct LightRegion {
    static constexpr i32 kMargin = 16;
    static constexpr i32 kSize = kChunkSize + 2 * kMargin; // 64
    static constexpr u32 kVolume = static_cast<u32>(kSize * kSize * kSize);

    ChunkCoord coord;
    std::vector<BlockId> blocks = std::vector<BlockId>(kVolume, kAir);
    // kSize * kSize flags, column(x, z): 1 if nothing opaque lies above the region in that column.
    std::vector<u8> skyOpen = std::vector<u8>(static_cast<usize>(kSize * kSize), 1);

    // x, y, z in [-16, 48), relative to the chunk origin.
    static constexpr u32 index(i32 x, i32 y, i32 z) {
        return static_cast<u32>((x + kMargin) + (z + kMargin) * kSize + (y + kMargin) * kSize * kSize);
    }
    static constexpr u32 column(i32 x, i32 z) { return static_cast<u32>((x + kMargin) + (z + kMargin) * kSize); }
    BlockId at(i32 x, i32 y, i32 z) const { return blocks[index(x, y, z)]; }
    void set(i32 x, i32 y, i32 z, BlockId id) { blocks[index(x, y, z)] = id; }
};

// Copies the 3x3x3 chunks around c (unloaded chunks read as air) and decides
// sky access per column by scanning loaded chunks above the region, up to
// maxSkyScanChunks chunks. The scan stops at the first unloaded chunk, which
// counts as open sky (unloaded reads as air everywhere in World).
LightRegion gatherLightRegion(const World& world, ChunkCoord c, u32 maxSkyScanChunks = 16);

// Light of the chunk's 34^3 meshing neighbourhood, in ChunkNeighborhood::index
// order, packed with packLight. Resizes out to ChunkNeighborhood::kVolume.
// Pure and thread-safe: call it from meshing jobs.
void computeNeighborhoodLight(const LightRegion& region, const BlockRegistry& registry, std::vector<u8>& out);

} // namespace dc::world
