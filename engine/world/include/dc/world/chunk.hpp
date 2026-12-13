#pragma once
// One 32^3 chunk of block ids (frozen interface).
//
// Storage is private: WS0 uses a dense array; WS2 switches to palette
// compression without changing this API. Chunk data never holds pointers to
// other objects, so it can be copied to worker threads, the network and disk.

#include <optional>
#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/coords.hpp"

namespace dc::world {

class ChunkData {
public:
    ChunkData();                       // all air
    explicit ChunkData(BlockId fill);

    BlockId get(ivec3 local) const;
    BlockId get(u32 index) const;
    void set(ivec3 local, BlockId id);
    void set(u32 index, BlockId id);
    void fill(BlockId id);

    // True if every voxel holds the same id (fast paths for all-air / all-stone).
    bool isUniform() const;
    bool isEmpty() const { return isUniform() && get(0u) == kAir; }

    // Expands to a dense array in localIndex order (dst.size() must be kChunkVolume).
    void copyTo(std::span<BlockId> dst) const;
    void copyFrom(std::span<const BlockId> src);

    // Incremented on every change; lets caches (meshes, replication) detect staleness.
    u32 revision() const { return m_revision; }

    // Approximate heap bytes used (for memory stats).
    usize memoryBytes() const;

private:
    std::vector<BlockId> m_blocks; // WS2: replace with palette + packed indices
    u32 m_revision = 0;
};

// Serialized form for region files and network chunk snapshots.
// Format is versioned; WS2/WS8 add zstd compression behind it.
std::vector<std::byte> encodeChunk(const ChunkData& chunk);
std::optional<ChunkData> decodeChunk(std::span<const std::byte> bytes);

// A chunk plus a one-voxel border from its 26 neighbours, as a dense 34^3
// array. This is everything the mesher needs, copied once so meshing jobs never
// touch the live world. Missing neighbours are filled with `outside` (air by default).
struct ChunkNeighborhood {
    static constexpr i32 kSize = kChunkSize + 2; // 34
    static constexpr u32 kVolume = static_cast<u32>(kSize * kSize * kSize);

    ChunkCoord coord;
    u32 centerRevision = 0; // ChunkData::revision() of the centre chunk when gathered
    std::vector<BlockId> blocks = std::vector<BlockId>(kVolume, kAir);

    // x, y, z in [-1, 32].
    static constexpr u32 index(i32 x, i32 y, i32 z) {
        return static_cast<u32>((x + 1) + (z + 1) * kSize + (y + 1) * kSize * kSize);
    }
    BlockId at(i32 x, i32 y, i32 z) const { return blocks[index(x, y, z)]; }
    void set(i32 x, i32 y, i32 z, BlockId id) { blocks[index(x, y, z)] = id; }

    // Optional light for the same 34^3 voxels, packed (sky << 4) | block (see
    // dc/world/light.hpp). Empty means "no light computed": meshers then use
    // full sky light and no block light.
    std::vector<u8> light;
    u8 lightAt(i32 x, i32 y, i32 z) const { return light.empty() ? u8{0xF0} : light[index(x, y, z)]; }
};

} // namespace dc::world
