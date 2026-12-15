#include "dc/world/map.hpp"

#include <algorithm>

#include "dc/world/chunk.hpp"
#include "dc/world/coords.hpp"
#include "dc/world/world.hpp"

namespace dc::world {

namespace {

constexpr u32 kTileMagic = 0x544D4344u; // "DCMT"
constexpr u32 kStoreMagic = 0x4D4D4344u; // "DCMM"
constexpr u32 kVersion = 1;

void put8(std::vector<std::byte>& out, u8 v) { out.push_back(static_cast<std::byte>(v)); }
void put16(std::vector<std::byte>& out, u16 v) {
    put8(out, static_cast<u8>(v & 0xFFu));
    put8(out, static_cast<u8>(v >> 8));
}
void put32(std::vector<std::byte>& out, u32 v) {
    for (int i = 0; i < 4; ++i)
        put8(out, static_cast<u8>((v >> (8 * i)) & 0xFFu));
}

struct In {
    std::span<const std::byte> b;
    usize pos = 0;
    bool ok = true;
    bool need(usize n) {
        if (!ok || b.size() - pos < n)
            ok = false;
        return ok;
    }
    u8 get8() { return need(1) ? static_cast<u8>(b[pos++]) : u8{0}; }
    u16 get16() {
        const u16 lo = get8();
        return static_cast<u16>(lo | (get8() << 8));
    }
    u32 get32() {
        u32 v = 0;
        for (int i = 0; i < 4; ++i)
            v |= static_cast<u32>(get8()) << (8 * i);
        return v;
    }
};

// Runs of identical columns: [u16 run][u16 block][u16 height]. Unexplored
// tiles and flat seas collapse to a handful of runs.
void writeTileBody(std::vector<std::byte>& out, const MapTile& t) {
    put32(out, static_cast<u32>(t.coord.x));
    put32(out, static_cast<u32>(t.coord.z));
    put32(out, t.revision);
    u32 i = 0;
    while (i < kMapTileColumns) {
        u32 j = i + 1;
        while (j < kMapTileColumns && t.columns[j] == t.columns[i])
            ++j;
        put16(out, static_cast<u16>(j - i));
        put16(out, t.columns[i].block);
        put16(out, static_cast<u16>(t.columns[i].height));
        i = j;
    }
}

bool readTileBody(In& in, MapTile& t) {
    t.coord.x = static_cast<i32>(in.get32());
    t.coord.z = static_cast<i32>(in.get32());
    t.revision = in.get32();
    u32 i = 0;
    while (in.ok && i < kMapTileColumns) {
        const u32 run = in.get16();
        MapColumn c;
        c.block = in.get16();
        c.height = static_cast<i16>(in.get16());
        if (!in.ok || run == 0 || i + run > kMapTileColumns)
            return false;
        std::fill_n(t.columns.begin() + i, run, c);
        i += run;
    }
    return in.ok;
}

} // namespace

std::optional<MapColumn> surveyColumn(const World& world, i32 x, i32 z, i32 topY, i32 bottomY) {
    if (topY < bottomY)
        return std::nullopt;
    const BlockRegistry& reg = world.registry();
    const i32 lx = x & kChunkMask, lz = z & kChunkMask;
    const i32 cx = floorDivChunk(x), cz = floorDivChunk(z);
    for (i32 cy = floorDivChunk(topY); cy >= floorDivChunk(bottomY); --cy) {
        const ChunkData* chunk = world.findChunk(ChunkCoord{cx, cy, cz});
        if (!chunk)
            continue;
        if (chunk->isEmpty())
            continue;
        const i32 base = cy * kChunkSize;
        const i32 hi = std::min(kChunkMask, topY - base);
        const i32 lo = std::max(0, bottomY - base);
        for (i32 ly = hi; ly >= lo; --ly) {
            const BlockId b = chunk->get(localIndex(lx, ly, lz));
            if (b == kAir || reg.shape(b) == BlockShape::Cross)
                continue;
            const i32 y = std::clamp(base + ly, -32767, 32767);
            return MapColumn{b, static_cast<i16>(y)};
        }
    }
    return std::nullopt;
}

bool MapStore::set(i32 x, i32 z, MapColumn column) {
    const MapTileCoord c = mapTileOf(x, z);
    auto it = m_tiles.find(c);
    if (it == m_tiles.end()) {
        if (!column.explored())
            return false;
        it = m_tiles.emplace(c, MapTile{}).first;
        it->second.coord = c;
    }
    MapColumn& slot = it->second.columns[mapColumnIndex(x, z)];
    if (slot == column)
        return false;
    slot = column;
    ++it->second.revision;
    return true;
}

MapColumn MapStore::get(i32 x, i32 z) const {
    const auto it = m_tiles.find(mapTileOf(x, z));
    return it == m_tiles.end() ? MapColumn{} : it->second.columns[mapColumnIndex(x, z)];
}

const MapTile* MapStore::tile(MapTileCoord c) const {
    const auto it = m_tiles.find(c);
    return it == m_tiles.end() ? nullptr : &it->second;
}

void MapStore::apply(const MapTile& tile) { m_tiles[tile.coord] = tile; }

usize MapStore::exploredColumns() const {
    usize n = 0;
    for (const auto& [c, t] : m_tiles)
        for (const MapColumn& col : t.columns)
            n += col.explored() ? 1u : 0u;
    return n;
}

std::vector<std::byte> encodeMapTile(const MapTile& tile) {
    std::vector<std::byte> out;
    put32(out, kTileMagic);
    writeTileBody(out, tile);
    return out;
}

std::optional<MapTile> decodeMapTile(std::span<const std::byte> bytes) {
    In in{bytes};
    if (in.get32() != kTileMagic)
        return std::nullopt;
    MapTile t;
    if (!readTileBody(in, t) || in.pos != bytes.size())
        return std::nullopt;
    return t;
}

std::vector<std::byte> encodeMap(const MapStore& store) {
    std::vector<std::byte> out;
    put32(out, kStoreMagic);
    put32(out, kVersion);
    put32(out, static_cast<u32>(store.tileCount()));
    store.forEachTile([&](const MapTile& t) { writeTileBody(out, t); });
    return out;
}

std::optional<MapStore> decodeMap(std::span<const std::byte> bytes) {
    In in{bytes};
    if (in.get32() != kStoreMagic || in.get32() != kVersion)
        return std::nullopt;
    const u32 n = in.get32();
    // Every tile takes at least 12 + 6 bytes.
    if (!in.ok || static_cast<u64>(n) * 18 > bytes.size() - in.pos)
        return std::nullopt;
    MapStore store;
    for (u32 i = 0; i < n; ++i) {
        MapTile t;
        if (!readTileBody(in, t))
            return std::nullopt;
        store.apply(t);
    }
    if (in.pos != bytes.size())
        return std::nullopt;
    return store;
}

} // namespace dc::world
