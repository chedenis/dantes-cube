#pragma once
// World saves (frozen interface). Chunks are grouped into region files of
// 16 x 16 x 16 chunks on disk ("r.<x>.<y>.<z>.dcr"), each chunk stored with
// encodeChunk(). Only the server saves; clients never write the world.

#include <filesystem>
#include <memory>
#include <optional>

#include "dc/core/types.hpp"
#include "dc/world/chunk.hpp"

namespace dc::world {

inline constexpr i32 kRegionChunks = 16;

struct WorldMeta {
    u64 seed = 0;
    u32 formatVersion = 1;
    u64 gameTick = 0;
    u32 dayClock = 0; // day/night clock in ticks (dc/world/day_cycle.hpp); 0 in older saves
};

class RegionStore : NonCopyable {
public:
    // Opens or creates the save directory.
    static std::unique_ptr<RegionStore> open(const std::filesystem::path& dir);
    virtual ~RegionStore() = default;

    virtual std::optional<ChunkData> loadChunk(ChunkCoord c) = 0;
    virtual bool saveChunk(ChunkCoord c, const ChunkData& data) = 0;

    virtual std::optional<WorldMeta> loadMeta() = 0;
    virtual bool saveMeta(const WorldMeta& meta) = 0;

    // Writes buffered chunks to disk.
    virtual bool flush() = 0;
};

} // namespace dc::world
