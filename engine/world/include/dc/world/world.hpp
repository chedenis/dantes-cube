#pragma once
// The voxel world: a sparse map of loaded chunks (frozen interface).
//
// Threading: World is owned by one thread (the sim thread on the server, the
// main thread on a client). Worker jobs never touch it directly; they get
// copies (ChunkNeighborhood, ChunkData) and hand results back.

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "dc/core/types.hpp"
#include "dc/world/block.hpp"
#include "dc/world/chunk.hpp"
#include "dc/world/raycast.hpp"

namespace dc::world {

class World : NonCopyable {
public:
    explicit World(const BlockRegistry& registry);
    ~World();
    World(World&&) noexcept;
    World& operator=(World&&) noexcept;

    const BlockRegistry& registry() const { return *m_registry; }

    // ---- Blocks --------------------------------------------------------
    // Unloaded chunks read as air.
    BlockId getBlock(ivec3 voxel) const;
    // Returns false (and changes nothing) if the chunk is not loaded.
    // Marks the chunk, and any neighbour whose border voxel changed, dirty.
    bool setBlock(ivec3 voxel, BlockId id);

    std::optional<RayHit> raycast(const Ray& ray, f32 maxDistance) const;

    // ---- Chunks --------------------------------------------------------
    bool hasChunk(ChunkCoord c) const;
    const ChunkData* findChunk(ChunkCoord c) const;
    // Inserts or replaces a chunk and marks it and its 6 face neighbours dirty.
    void insertChunk(ChunkCoord c, ChunkData data);
    // Returns the removed chunk (e.g. to save it), or nullopt if absent.
    std::optional<ChunkData> removeChunk(ChunkCoord c);
    usize chunkCount() const;
    void forEachChunk(const std::function<void(ChunkCoord, const ChunkData&)>& fn) const;

    // Copies the chunk and its one-voxel border into a meshing input.
    ChunkNeighborhood gatherNeighborhood(ChunkCoord c) const;

    // ---- Dirty queue ---------------------------------------------------
    // Chunks whose contents (or border) changed since the last drain, each once.
    // Clients feed this to meshing; the server feeds it to saving.
    void drainDirty(std::vector<ChunkCoord>& out);
    usize dirtyCount() const;

private:
    struct Impl;
    const BlockRegistry* m_registry;
    std::unique_ptr<Impl> m_impl;
};

} // namespace dc::world
