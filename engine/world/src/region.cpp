// WS2: region files on disk, zstd-compressed.
//
// A region holds 16 x 16 x 16 chunks in "r.<x>.<y>.<z>.dcr":
//
//   offset 0      header   : "DCRG" | u32 version (1) | u32 slot count (4096) | u32 reserved
//   offset 16     table    : 4096 x { u64 offset, u32 size, u32 reserved }   (size 0 = no chunk)
//   offset 65552  blobs    : one zstd frame (with content checksum) per chunk, holding encodeChunk()
//
// Slot index = x + z*16 + y*256 with x, y, z the chunk's position inside the region.
// All integers are little-endian.
//
// Writes only ever append blobs and then rewrite the table, so a crash part way
// through a flush leaves the old table pointing at old, intact blobs. When dead
// blobs outweigh live ones the region is rewritten to "<name>.tmp" and renamed
// over the original.
//
// saveChunk() only buffers (encoded, uncompressed); flush() compresses and
// writes. loadChunk() sees buffered chunks first. The destructor flushes.

#include "dc/world/region.hpp"

#include <zstd.h>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <format>
#include <map>
#include <tuple>
#include <unordered_map>

#include "dc/core/file.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"

namespace dc::world {
namespace {

constexpr std::array<char, 4> kRegionMagic{'D', 'C', 'R', 'G'};
constexpr u32 kRegionVersion = 1;
constexpr u32 kSlots = kRegionChunks * kRegionChunks * kRegionChunks; // 4096
constexpr usize kHeaderBytes = 16;
constexpr usize kEntryBytes = 16;
constexpr usize kTableBytes = kSlots * kEntryBytes;
constexpr u64 kDataStart = kHeaderBytes + kTableBytes;
constexpr usize kMaxRawChunkBytes = 4 + 2 * (256 + kChunkVolume) + 16; // largest encodeChunk() output
constexpr u64 kCompactMinWaste = 1u << 20;                             // don't bother below 1 MiB
constexpr int kZstdLevel = 3;

constexpr std::array<char, 4> kMetaMagic{'D', 'C', 'W', 'M'};
constexpr u32 kMetaVersion = 1;

void putLE(std::byte* p, u64 v, int bytes) {
    for (int i = 0; i < bytes; ++i)
        p[i] = static_cast<std::byte>((v >> (8 * i)) & 0xFF);
}
u64 getLE(const std::byte* p, int bytes) {
    u64 v = 0;
    for (int i = 0; i < bytes; ++i)
        v |= static_cast<u64>(p[i]) << (8 * i);
    return v;
}

constexpr i32 floorDivRegion(i32 a) { return a >> 4; } // kRegionChunks == 16
static_assert(kRegionChunks == 16);

struct RegionKey {
    ivec3 v{0};
    bool operator==(const RegionKey&) const = default;
};
struct RegionKeyHash {
    usize operator()(const RegionKey& k) const noexcept { return static_cast<usize>(hashIvec3(k.v.x, k.v.y, k.v.z)); }
};

RegionKey regionOf(ChunkCoord c) {
    return {ivec3(floorDivRegion(c.v.x), floorDivRegion(c.v.y), floorDivRegion(c.v.z))};
}
u32 slotOf(ChunkCoord c) {
    const ivec3 l{c.v.x & 15, c.v.y & 15, c.v.z & 15};
    return static_cast<u32>(l.x + l.z * 16 + l.y * 256);
}

struct FileCloser {
    void operator()(std::FILE* f) const { std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

File openFile(const std::filesystem::path& p, const char* mode) {
#ifdef _WIN32
    std::wstring wmode(mode, mode + std::strlen(mode));
    return File(_wfopen(p.c_str(), wmode.c_str()));
#else
    return File(std::fopen(p.c_str(), mode));
#endif
}

bool seek(std::FILE* f, u64 offset) {
#ifdef _WIN32
    return _fseeki64(f, static_cast<__int64>(offset), SEEK_SET) == 0;
#else
    return fseeko(f, static_cast<off_t>(offset), SEEK_SET) == 0;
#endif
}

bool readAt(std::FILE* f, u64 offset, std::byte* dst, usize n) {
    return seek(f, offset) && std::fread(dst, 1, n, f) == n;
}
bool writeAt(std::FILE* f, u64 offset, const std::byte* src, usize n) {
    return seek(f, offset) && std::fwrite(src, 1, n, f) == n;
}

struct Slot {
    u64 offset = 0;
    u32 size = 0;
};

struct Region {
    std::array<Slot, kSlots> table{};
    u64 fileEnd = kDataStart; // where the next blob is appended
    u64 liveBytes = 0;        // sum of live blob sizes
    bool exists = false;      // file is on disk
};

class FileRegionStore final : public RegionStore {
public:
    explicit FileRegionStore(std::filesystem::path dir)
        : m_dir(std::move(dir)), m_cctx(ZSTD_createCCtx()), m_dctx(ZSTD_createDCtx()) {
        ZSTD_CCtx_setParameter(m_cctx, ZSTD_c_compressionLevel, kZstdLevel);
        ZSTD_CCtx_setParameter(m_cctx, ZSTD_c_checksumFlag, 1);
    }
    ~FileRegionStore() override {
        flush();
        ZSTD_freeCCtx(m_cctx);
        ZSTD_freeDCtx(m_dctx);
    }

    std::optional<ChunkData> loadChunk(ChunkCoord c) override {
        DC_PROFILE_ZONE();
        if (auto it = m_pending.find(c); it != m_pending.end())
            return decodeChunk(it->second);

        const RegionKey key = regionOf(c);
        Region* r = region(key);
        if (!r || !r->exists)
            return std::nullopt;
        const Slot s = r->table[slotOf(c)];
        if (s.size == 0)
            return std::nullopt;

        File f = openFile(regionPath(key), "rb");
        m_blob.resize(s.size);
        if (!f || !readAt(f.get(), s.offset, m_blob.data(), s.size)) {
            DC_LOG_ERROR("world: can't read chunk ({}, {}, {}) from {}", c.v.x, c.v.y, c.v.z,
                         regionPath(key).string());
            return std::nullopt;
        }
        return decompressChunk(c, m_blob);
    }

    bool saveChunk(ChunkCoord c, const ChunkData& data) override {
        m_pending.insert_or_assign(c, encodeChunk(data));
        return true;
    }

    std::optional<WorldMeta> loadMeta() override {
        auto bytes = fs::readBinary(m_dir / "world.meta");
        if (!bytes)
            return std::nullopt;
        const auto& b = *bytes;
        if (b.size() != 32 || std::memcmp(b.data(), kMetaMagic.data(), 4) != 0 || getLE(b.data() + 4, 4) != kMetaVersion) {
            DC_LOG_ERROR("world: {} is not a valid world.meta", (m_dir / "world.meta").string());
            return std::nullopt;
        }
        WorldMeta m;
        m.seed = getLE(b.data() + 8, 8);
        m.formatVersion = static_cast<u32>(getLE(b.data() + 16, 4));
        m.gameTick = getLE(b.data() + 20, 8);
        m.dayClock = static_cast<u32>(getLE(b.data() + 28, 4)); // was padding (0) before day/night
        return m;
    }

    bool saveMeta(const WorldMeta& meta) override {
        std::array<std::byte, 32> b{};
        std::memcpy(b.data(), kMetaMagic.data(), 4);
        putLE(b.data() + 4, kMetaVersion, 4);
        putLE(b.data() + 8, meta.seed, 8);
        putLE(b.data() + 16, meta.formatVersion, 4);
        putLE(b.data() + 20, meta.gameTick, 8);
        putLE(b.data() + 28, meta.dayClock, 4);
        return fs::writeBinaryAtomic(m_dir / "world.meta", b);
    }

    bool flush() override {
        DC_PROFILE_ZONE();
        if (m_pending.empty())
            return true;
        // Group by region so each file is opened once.
        std::map<std::tuple<i32, i32, i32>, std::vector<ChunkCoord>> byRegion;
        for (const auto& [c, bytes] : m_pending) {
            const RegionKey k = regionOf(c);
            byRegion[{k.v.x, k.v.y, k.v.z}].push_back(c);
        }
        bool ok = true;
        for (const auto& [kt, coords] : byRegion) {
            const RegionKey key{ivec3(std::get<0>(kt), std::get<1>(kt), std::get<2>(kt))};
            if (writeRegion(key, coords)) {
                for (const ChunkCoord& c : coords)
                    m_pending.erase(c);
            } else {
                ok = false; // keep them buffered; a later flush retries
            }
        }
        return ok;
    }

private:
    std::filesystem::path regionPath(RegionKey k) const {
        return m_dir / std::format("r.{}.{}.{}.dcr", k.v.x, k.v.y, k.v.z);
    }

    // Loads (and caches) a region's table. Returns nullptr only if the file exists but is unreadable.
    Region* region(RegionKey key) {
        if (auto it = m_regions.find(key); it != m_regions.end())
            return &it->second;
        Region r;
        const auto path = regionPath(key);
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) {
            File f = openFile(path, "rb");
            std::vector<std::byte> head(kDataStart);
            if (!f || !readAt(f.get(), 0, head.data(), head.size()) ||
                std::memcmp(head.data(), kRegionMagic.data(), 4) != 0 || getLE(head.data() + 4, 4) != kRegionVersion ||
                getLE(head.data() + 8, 4) != kSlots) {
                DC_LOG_ERROR("world: {} is not a valid region file", path.string());
                return nullptr;
            }
            const u64 fileSize = std::filesystem::file_size(path, ec);
            r.exists = true;
            r.fileEnd = std::max<u64>(kDataStart, ec ? kDataStart : fileSize);
            for (u32 i = 0; i < kSlots; ++i) {
                const std::byte* e = head.data() + kHeaderBytes + i * kEntryBytes;
                Slot s{getLE(e, 8), static_cast<u32>(getLE(e + 8, 4))};
                if (s.size != 0 && (s.offset < kDataStart || s.offset + s.size > r.fileEnd)) {
                    DC_LOG_WARN("world: {} slot {} points past the end of the file; dropping it", path.string(), i);
                    s = {};
                }
                r.table[i] = s;
                r.liveBytes += s.size;
            }
        }
        return &m_regions.emplace(key, r).first->second;
    }

    std::optional<ChunkData> decompressChunk(ChunkCoord c, std::span<const std::byte> blob) {
        const unsigned long long rawSize = ZSTD_getFrameContentSize(blob.data(), blob.size());
        if (rawSize == ZSTD_CONTENTSIZE_ERROR || rawSize == ZSTD_CONTENTSIZE_UNKNOWN || rawSize > kMaxRawChunkBytes) {
            DC_LOG_ERROR("world: chunk ({}, {}, {}) has a corrupt zstd frame", c.v.x, c.v.y, c.v.z);
            return std::nullopt;
        }
        m_raw.resize(static_cast<usize>(rawSize));
        const usize got = ZSTD_decompressDCtx(m_dctx, m_raw.data(), m_raw.size(), blob.data(), blob.size());
        if (ZSTD_isError(got) || got != rawSize) {
            DC_LOG_ERROR("world: chunk ({}, {}, {}) failed to decompress: {}", c.v.x, c.v.y, c.v.z,
                         ZSTD_isError(got) ? ZSTD_getErrorName(got) : "size mismatch");
            return std::nullopt;
        }
        auto chunk = decodeChunk(m_raw);
        if (!chunk)
            DC_LOG_ERROR("world: chunk ({}, {}, {}) has an unknown encoding", c.v.x, c.v.y, c.v.z);
        return chunk;
    }

    bool compress(std::span<const std::byte> raw, std::vector<std::byte>& out) {
        out.resize(ZSTD_compressBound(raw.size()));
        const usize n = ZSTD_compress2(m_cctx, out.data(), out.size(), raw.data(), raw.size());
        if (ZSTD_isError(n)) {
            DC_LOG_ERROR("world: zstd compression failed: {}", ZSTD_getErrorName(n));
            return false;
        }
        out.resize(n);
        return true;
    }

    static void encodeTable(const Region& r, std::vector<std::byte>& head) {
        head.assign(kDataStart, std::byte{0});
        std::memcpy(head.data(), kRegionMagic.data(), 4);
        putLE(head.data() + 4, kRegionVersion, 4);
        putLE(head.data() + 8, kSlots, 4);
        for (u32 i = 0; i < kSlots; ++i) {
            std::byte* e = head.data() + kHeaderBytes + i * kEntryBytes;
            putLE(e, r.table[i].offset, 8);
            putLE(e + 8, r.table[i].size, 4);
        }
    }

    bool writeRegion(RegionKey key, const std::vector<ChunkCoord>& coords) {
        Region* r = region(key);
        if (!r)
            return false;
        const auto path = regionPath(key);

        std::error_code ec;
        std::filesystem::create_directories(m_dir, ec);
        File f = openFile(path, r->exists ? "r+b" : "w+b");
        if (!f) {
            DC_LOG_ERROR("world: can't open {} for writing", path.string());
            return false;
        }
        Region next = *r;
        if (!r->exists) {
            next.fileEnd = kDataStart;
            encodeTable(next, m_head); // placeholder table so the blob offsets are valid
            if (!writeAt(f.get(), 0, m_head.data(), m_head.size()))
                return false;
        }
        // 1. Append the new blobs.
        for (const ChunkCoord& c : coords) {
            if (!compress(m_pending.at(c), m_blob))
                return false;
            if (!writeAt(f.get(), next.fileEnd, m_blob.data(), m_blob.size())) {
                DC_LOG_ERROR("world: write to {} failed", path.string());
                return false;
            }
            Slot& s = next.table[slotOf(c)];
            next.liveBytes -= s.size;
            s = {next.fileEnd, static_cast<u32>(m_blob.size())};
            next.liveBytes += s.size;
            next.fileEnd += m_blob.size();
        }
        // 2. Make the blobs durable before the table that points at them.
        if (std::fflush(f.get()) != 0)
            return false;
        encodeTable(next, m_head);
        if (!writeAt(f.get(), 0, m_head.data(), m_head.size()) || std::fflush(f.get()) != 0) {
            DC_LOG_ERROR("world: writing the table of {} failed", path.string());
            return false;
        }
        f.reset();
        next.exists = true;
        *r = next;

        const u64 waste = r->fileEnd - kDataStart - r->liveBytes;
        if (waste > kCompactMinWaste && waste > r->liveBytes)
            compact(key, *r);
        return true;
    }

    // Rewrites a region with only its live blobs. Failure leaves the old file in place.
    void compact(RegionKey key, Region& r) {
        DC_PROFILE_ZONE();
        const auto path = regionPath(key);
        auto tmp = path;
        tmp += ".tmp";
        File in = openFile(path, "rb");
        File out = openFile(tmp, "wb");
        if (!in || !out)
            return;
        Region next = r;
        next.fileEnd = kDataStart;
        encodeTable(next, m_head);
        if (!writeAt(out.get(), 0, m_head.data(), m_head.size()))
            return;
        for (Slot& s : next.table) {
            if (s.size == 0)
                continue;
            m_blob.resize(s.size);
            if (!readAt(in.get(), s.offset, m_blob.data(), s.size) ||
                !writeAt(out.get(), next.fileEnd, m_blob.data(), s.size))
                return;
            s.offset = next.fileEnd;
            next.fileEnd += s.size;
        }
        encodeTable(next, m_head);
        if (!writeAt(out.get(), 0, m_head.data(), m_head.size()) || std::fflush(out.get()) != 0)
            return;
        in.reset();
        out.reset();
        std::error_code ec;
        std::filesystem::rename(tmp, path, ec);
        if (ec) {
            DC_LOG_WARN("world: compacting {} failed: {}", path.string(), ec.message());
            std::filesystem::remove(tmp, ec);
            return;
        }
        r = next;
    }

    std::filesystem::path m_dir;
    ZSTD_CCtx* m_cctx;
    ZSTD_DCtx* m_dctx;
    std::unordered_map<ChunkCoord, std::vector<std::byte>, ChunkCoordHash> m_pending;
    std::unordered_map<RegionKey, Region, RegionKeyHash> m_regions;
    // Reused buffers (no allocation per chunk once they've grown).
    std::vector<std::byte> m_blob;
    std::vector<std::byte> m_raw;
    std::vector<std::byte> m_head;
};

} // namespace

std::unique_ptr<RegionStore> RegionStore::open(const std::filesystem::path& dir) {
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec || !std::filesystem::is_directory(dir, ec)) {
        DC_LOG_ERROR("world: can't create save directory {}: {}", dir.string(), ec.message());
        return nullptr;
    }
    return std::make_unique<FileRegionStore>(dir);
}

} // namespace dc::world
