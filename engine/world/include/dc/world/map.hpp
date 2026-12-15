#pragma once
// Maps (frozen interface, workstream P): the world seen from the sky, one
// column at a time. The server surveys the columns around every player who
// carries a map item, keeps them in one MapStore per world (everyone's
// exploring fills the same map, which suits co-op), saves it beside the
// regions ("map.dcm") and replicates it to clients in tiles. Clients colour
// each column from its block and shade it by height when they draw a map.

#include <array>
#include <limits>
#include <optional>
#include <span>
#include <unordered_map>
#include <vector>

#include "dc/core/hash.hpp"
#include "dc/core/types.hpp"
#include "dc/world/block.hpp"

namespace dc::world {

class World;

inline constexpr i32 kMapTileShift = 5;
inline constexpr i32 kMapTileSize = 1 << kMapTileShift; // columns per tile side: one chunk's footprint
inline constexpr u32 kMapTileColumns = kMapTileSize * kMapTileSize;
inline constexpr i16 kMapUnexplored = std::numeric_limits<i16>::min();

// The top of one column as seen from above: the highest block that is not
// air or a cross plant (fluids count, so seas and lava show), and its voxel
// height (clamped to i16).
struct MapColumn {
    BlockId block = kAir;
    i16 height = kMapUnexplored; // kMapUnexplored: nobody has surveyed it yet
    constexpr bool explored() const { return height != kMapUnexplored; }
    bool operator==(const MapColumn&) const = default;
};

// Which tile a column is in: floor(column / kMapTileSize), like ChunkCoord's x and z.
struct MapTileCoord {
    i32 x = 0;
    i32 z = 0;
    bool operator==(const MapTileCoord&) const = default;
};
struct MapTileCoordHash {
    usize operator()(const MapTileCoord& c) const noexcept { return static_cast<usize>(hashIvec3(c.x, 0, c.z)); }
};
constexpr MapTileCoord mapTileOf(i32 columnX, i32 columnZ) {
    return {columnX >> kMapTileShift, columnZ >> kMapTileShift};
}
constexpr u32 mapColumnIndex(i32 columnX, i32 columnZ) {
    return static_cast<u32>(columnX & (kMapTileSize - 1)) +
           static_cast<u32>(columnZ & (kMapTileSize - 1)) * static_cast<u32>(kMapTileSize);
}

struct MapTile {
    MapTileCoord coord;
    u32 revision = 0; // bumped by every change; replication resends newer revisions
    std::array<MapColumn, kMapTileColumns> columns{}; // index = mapColumnIndex()
    bool operator==(const MapTile&) const = default;
};

// Looks down column (x, z) from voxel height topY to bottomY (inclusive) and
// returns the first block that is not air or a cross plant. Columns whose
// chunks in that range are not loaded, or that hold nothing but air there,
// return nullopt (nothing to record yet).
std::optional<MapColumn> surveyColumn(const World& world, i32 x, i32 z, i32 topY, i32 bottomY);

class MapStore {
public:
    // Records a surveyed column. True if it changed (its tile's revision is bumped).
    bool set(i32 x, i32 z, MapColumn column);
    MapColumn get(i32 x, i32 z) const; // unexplored when never set
    const MapTile* tile(MapTileCoord c) const;
    // Replaces a whole tile (clients applying an update, loading a save).
    void apply(const MapTile& tile);
    usize tileCount() const { return m_tiles.size(); }
    usize exploredColumns() const;
    void clear() { m_tiles.clear(); }
    // Calls fn(const MapTile&) for every tile, in no particular order.
    template <class Fn> void forEachTile(Fn&& fn) const {
        for (const auto& [coord, t] : m_tiles)
            fn(t);
    }

private:
    std::unordered_map<MapTileCoord, MapTile, MapTileCoordHash> m_tiles;
};

// One tile in a compact form (run-length coded columns), shared by the wire
// protocol and the save file.
std::vector<std::byte> encodeMapTile(const MapTile& tile);
std::optional<MapTile> decodeMapTile(std::span<const std::byte> bytes);

// Save-file form of a whole store ("map.dcm" in the world folder), versioned.
std::vector<std::byte> encodeMap(const MapStore& store);
std::optional<MapStore> decodeMap(std::span<const std::byte> bytes);

} // namespace dc::world
