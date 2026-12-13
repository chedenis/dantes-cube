#pragma once
// Voxel and chunk coordinates (frozen). One voxel = 1 m. Chunks are cubic,
// 32 x 32 x 32, and the world is unbounded in all three axes, including depth.
//
//   world voxel  (ivec3)       : absolute block position
//   ChunkCoord                 : which chunk, = floor(voxel / 32)
//   local voxel  (ivec3 0..31) : position inside the chunk
//   local index  (u32)         : x + z*32 + y*32*32   (Y-major layers, X fastest)

#include <functional>

#include "dc/core/hash.hpp"
#include "dc/core/types.hpp"

namespace dc::world {

inline constexpr i32 kChunkShift = 5;
inline constexpr i32 kChunkSize = 1 << kChunkShift; // 32
inline constexpr i32 kChunkMask = kChunkSize - 1;
inline constexpr u32 kChunkArea = kChunkSize * kChunkSize;
inline constexpr u32 kChunkVolume = kChunkArea * kChunkSize; // 32768

struct ChunkCoord {
    ivec3 v{0};

    constexpr ChunkCoord() = default;
    constexpr explicit ChunkCoord(ivec3 c) : v(c) {}
    constexpr ChunkCoord(i32 x, i32 y, i32 z) : v(x, y, z) {}

    constexpr bool operator==(const ChunkCoord&) const = default;

    // World-space voxel position of this chunk's (0,0,0) corner.
    constexpr ivec3 origin() const { return v * kChunkSize; }
};

// Floor division by 32 that is correct for negative coordinates (arithmetic shift).
constexpr i32 floorDivChunk(i32 a) { return a >> kChunkShift; }

constexpr ChunkCoord chunkOf(ivec3 voxel) {
    return ChunkCoord{floorDivChunk(voxel.x), floorDivChunk(voxel.y), floorDivChunk(voxel.z)};
}

constexpr ivec3 localOf(ivec3 voxel) { return {voxel.x & kChunkMask, voxel.y & kChunkMask, voxel.z & kChunkMask}; }

constexpr ivec3 toWorld(ChunkCoord c, ivec3 local) { return c.origin() + local; }

constexpr u32 localIndex(i32 x, i32 y, i32 z) {
    return static_cast<u32>(x) + static_cast<u32>(z) * kChunkSize + static_cast<u32>(y) * kChunkArea;
}
constexpr u32 localIndex(ivec3 l) { return localIndex(l.x, l.y, l.z); }

constexpr ivec3 localFromIndex(u32 i) {
    return {static_cast<i32>(i & kChunkMask), static_cast<i32>(i >> (2 * kChunkShift)),
            static_cast<i32>((i >> kChunkShift) & kChunkMask)};
}

constexpr bool isLocalInBounds(ivec3 l) {
    return l.x >= 0 && l.y >= 0 && l.z >= 0 && l.x < kChunkSize && l.y < kChunkSize && l.z < kChunkSize;
}

// Voxel containing a world-space point.
inline ivec3 voxelAt(vec3 p) { return ivec3(glm::floor(p)); }

// Six faces of a voxel (frozen order; meshing, textures and the vertex format depend on it).
enum class Face : u8 { PosX = 0, NegX, PosY, NegY, PosZ, NegZ, Count };
inline constexpr u32 kFaceCount = 6;

constexpr ivec3 faceNormal(Face f) {
    switch (f) {
    case Face::PosX: return {1, 0, 0};
    case Face::NegX: return {-1, 0, 0};
    case Face::PosY: return {0, 1, 0};
    case Face::NegY: return {0, -1, 0};
    case Face::PosZ: return {0, 0, 1};
    case Face::NegZ: return {0, 0, -1};
    default: return {0, 0, 0};
    }
}

constexpr Face oppositeFace(Face f) { return static_cast<Face>(static_cast<u8>(f) ^ 1u); }

struct ChunkCoordHash {
    usize operator()(const ChunkCoord& c) const noexcept {
        return static_cast<usize>(hashIvec3(c.v.x, c.v.y, c.v.z));
    }
};

} // namespace dc::world

template <> struct std::hash<dc::world::ChunkCoord> : dc::world::ChunkCoordHash {};
