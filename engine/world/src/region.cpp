// WS0 stub: an in-memory store so the server can "save" and reload within a
// process. WS2 replaces it with real region files on disk.

#include "dc/world/region.hpp"

#include <unordered_map>

#include "dc/core/log.hpp"

namespace dc::world {
namespace {

class MemoryRegionStore final : public RegionStore {
public:
    std::optional<ChunkData> loadChunk(ChunkCoord c) override {
        auto it = m_chunks.find(c);
        if (it == m_chunks.end())
            return std::nullopt;
        return decodeChunk(it->second);
    }
    bool saveChunk(ChunkCoord c, const ChunkData& data) override {
        m_chunks[c] = encodeChunk(data);
        return true;
    }
    std::optional<WorldMeta> loadMeta() override { return m_meta; }
    bool saveMeta(const WorldMeta& meta) override {
        m_meta = meta;
        return true;
    }
    bool flush() override { return true; }

private:
    std::unordered_map<ChunkCoord, std::vector<std::byte>, ChunkCoordHash> m_chunks;
    std::optional<WorldMeta> m_meta;
};

} // namespace

std::unique_ptr<RegionStore> RegionStore::open(const std::filesystem::path& dir) {
    DC_LOG_WARN("world: region files not implemented yet (WS2); '{}' is kept in memory only", dir.string());
    return std::make_unique<MemoryRegionStore>();
}

} // namespace dc::world
