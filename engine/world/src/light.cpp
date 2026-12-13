// Voxel light propagation (WS1): sky light and block light over a LightRegion.
//
// Both channels use the same bucketed flood fill: seeds go into the bucket of
// their level, buckets are drained from 15 down to 1, and a voxel spreads
// level-1 to each non-opaque neighbour that is darker. Every voxel is settled
// at its final (maximum) level the first time it is pushed at that level, so
// the work is linear in the number of lit voxels.

#include "dc/world/light.hpp"

#include <array>

#include "dc/core/profile.hpp"
#include "dc/world/world.hpp"

namespace dc::world {
namespace {

constexpr i32 S = LightRegion::kSize;
constexpr i32 M = LightRegion::kMargin;
constexpr u32 kStrideX = 1;
constexpr u32 kStrideZ = static_cast<u32>(S);
constexpr u32 kStrideY = static_cast<u32>(S * S);

// Opacity and emission for every voxel of the region, looked up once.
void classify(const LightRegion& r, const BlockRegistry& reg, std::vector<u8>& opaque, std::vector<u8>& emission,
              bool& anyEmitter) {
    const usize n = reg.size();
    std::vector<u8> opaqueOf(n), emissionOf(n);
    for (usize id = 0; id < n; ++id) {
        const BlockInfo& info = reg.info(static_cast<BlockId>(id));
        opaqueOf[id] = info.opaque ? 1 : 0;
        emissionOf[id] = static_cast<u8>(info.lightEmission > kMaxLight ? kMaxLight : info.lightEmission);
    }
    opaque.resize(LightRegion::kVolume);
    emission.resize(LightRegion::kVolume);
    anyEmitter = false;
    for (u32 i = 0; i < LightRegion::kVolume; ++i) {
        const BlockId b = r.blocks[i];
        if (b >= n) { // unknown id: treat as opaque, dark
            opaque[i] = 1;
            emission[i] = 0;
            continue;
        }
        opaque[i] = opaqueOf[b];
        emission[i] = emissionOf[b];
        anyEmitter |= emission[i] != 0;
    }
}

class Flood {
public:
    explicit Flood(std::vector<u8>& level) : m_level(level) {
        for (auto& b : m_buckets)
            b.reserve(4096);
    }

    void seed(u32 i, u8 lvl) {
        if (lvl > m_level[i]) {
            m_level[i] = lvl;
            m_buckets[lvl].push_back(i);
        }
    }

    // Queue a voxel already set to lvl (seeded in bulk by the caller).
    void enqueue(u32 i, u8 lvl) { m_buckets[lvl].push_back(i); }

    void run(const std::vector<u8>& opaque) {
        for (u32 lvl = kMaxLight; lvl >= 2; --lvl) {
            auto& bucket = m_buckets[lvl];
            const u8 next = static_cast<u8>(lvl - 1);
            for (usize k = 0; k < bucket.size(); ++k) {
                const u32 i = bucket[k];
                if (m_level[i] != lvl)
                    continue; // raised later by a brighter path
                const u32 x = i % kStrideZ;
                const u32 z = (i / kStrideZ) % static_cast<u32>(S);
                const u32 y = i / kStrideY;
                auto spread = [&](u32 j) {
                    if (!opaque[j] && m_level[j] < next) {
                        m_level[j] = next;
                        m_buckets[next].push_back(j);
                    }
                };
                if (x > 0) spread(i - kStrideX);
                if (x + 1 < static_cast<u32>(S)) spread(i + kStrideX);
                if (z > 0) spread(i - kStrideZ);
                if (z + 1 < static_cast<u32>(S)) spread(i + kStrideZ);
                if (y > 0) spread(i - kStrideY);
                if (y + 1 < static_cast<u32>(S)) spread(i + kStrideY);
            }
            bucket.clear();
        }
        m_buckets[1].clear();
        m_buckets[0].clear();
    }

private:
    std::vector<u8>& m_level;
    std::array<std::vector<u32>, kMaxLight + 1> m_buckets;
};

} // namespace

void computeNeighborhoodLight(const LightRegion& r, const BlockRegistry& reg, std::vector<u8>& out) {
    DC_PROFILE_ZONE();
    std::vector<u8> opaque, emission;
    bool anyEmitter = false;
    classify(r, reg, opaque, emission, anyEmitter);

    // Sky: open columns are 15 down to their first opaque voxel. Set them all
    // first, then enqueue only those beside a voxel they can still brighten:
    // above and below an open voxel are open (or opaque), so only the four
    // sideways neighbours matter. Most open air never enters the queue.
    std::vector<u8> sky(LightRegion::kVolume, 0);
    {
        for (i32 z = 0; z < S; ++z) {
            for (i32 x = 0; x < S; ++x) {
                if (!r.skyOpen[static_cast<u32>(x + z * S)])
                    continue;
                for (i32 y = S - 1; y >= 0; --y) {
                    const u32 i = static_cast<u32>(x) + static_cast<u32>(z) * kStrideZ + static_cast<u32>(y) * kStrideY;
                    if (opaque[i])
                        break;
                    sky[i] = kMaxLight;
                }
            }
        }
        Flood flood(sky);
        auto dim = [&](u32 j) { return !opaque[j] && sky[j] < kMaxLight - 1; };
        for (i32 y = 0; y < S; ++y) {
            for (i32 z = 0; z < S; ++z) {
                for (i32 x = 0; x < S; ++x) {
                    const u32 i = static_cast<u32>(x) + static_cast<u32>(z) * kStrideZ + static_cast<u32>(y) * kStrideY;
                    if (sky[i] != kMaxLight)
                        continue;
                    if ((x > 0 && dim(i - kStrideX)) || (x + 1 < S && dim(i + kStrideX)) ||
                        (z > 0 && dim(i - kStrideZ)) || (z + 1 < S && dim(i + kStrideZ)))
                        flood.enqueue(i, kMaxLight);
                }
            }
        }
        flood.run(opaque);
    }

    // Block light from emitters (opaque emitters shine into their neighbours).
    std::vector<u8> block(LightRegion::kVolume, 0);
    if (anyEmitter) {
        Flood flood(block);
        for (u32 i = 0; i < LightRegion::kVolume; ++i)
            if (emission[i])
                flood.seed(i, emission[i]);
        flood.run(opaque);
    }

    // Opaque voxels hold no light themselves (emitters included); the mesher
    // samples the air side of each face.
    out.resize(ChunkNeighborhood::kVolume);
    for (i32 y = -1; y <= kChunkSize; ++y) {
        for (i32 z = -1; z <= kChunkSize; ++z) {
            for (i32 x = -1; x <= kChunkSize; ++x) {
                const u32 i = LightRegion::index(x, y, z);
                out[ChunkNeighborhood::index(x, y, z)] = opaque[i] ? u8{0} : packLight(sky[i], block[i]);
            }
        }
    }
}

LightRegion gatherLightRegion(const World& world, ChunkCoord c, u32 maxSkyScanChunks) {
    DC_PROFILE_ZONE();
    LightRegion r;
    r.coord = c;
    std::vector<BlockId> dense(kChunkVolume);

    // 3x3x3 chunks; the region covers the inner half of each neighbour.
    for (i32 dy = -1; dy <= 1; ++dy) {
        for (i32 dz = -1; dz <= 1; ++dz) {
            for (i32 dx = -1; dx <= 1; ++dx) {
                const ChunkData* chunk = world.findChunk(ChunkCoord(c.v + ivec3(dx, dy, dz)));
                if (!chunk || chunk->isEmpty())
                    continue; // air
                auto range = [](i32 d, i32& lo, i32& hi) { // local range inside that chunk
                    lo = d < 0 ? kChunkSize - M : 0;
                    hi = d > 0 ? M : kChunkSize;
                };
                i32 x0, x1, y0, y1, z0, z1;
                range(dx, x0, x1);
                range(dy, y0, y1);
                range(dz, z0, z1);
                if (chunk->isUniform()) {
                    const BlockId b = chunk->get(0u);
                    for (i32 y = y0; y < y1; ++y)
                        for (i32 z = z0; z < z1; ++z)
                            for (i32 x = x0; x < x1; ++x)
                                r.set(x + dx * kChunkSize, y + dy * kChunkSize, z + dz * kChunkSize, b);
                    continue;
                }
                chunk->copyTo(dense);
                for (i32 y = y0; y < y1; ++y)
                    for (i32 z = z0; z < z1; ++z)
                        for (i32 x = x0; x < x1; ++x)
                            r.set(x + dx * kChunkSize, y + dy * kChunkSize, z + dz * kChunkSize,
                                  dense[localIndex(x, y, z)]);
            }
        }
    }

    // Sky access: scan up from the region's top (local y 48 of the centre = 16 in chunk y+1).
    const BlockRegistry& reg = world.registry();
    for (i32 dz = -1; dz <= 1; ++dz) {
        for (i32 dx = -1; dx <= 1; ++dx) {
            i32 x0, x1, z0, z1;
            x0 = dx < 0 ? kChunkSize - M : 0;
            x1 = dx > 0 ? M : kChunkSize;
            z0 = dz < 0 ? kChunkSize - M : 0;
            z1 = dz > 0 ? M : kChunkSize;
            i32 open = (x1 - x0) * (z1 - z0);
            for (u32 k = 0; k <= maxSkyScanChunks && open > 0; ++k) {
                const ChunkData* chunk = world.findChunk(ChunkCoord(c.v + ivec3(dx, 1 + static_cast<i32>(k), dz)));
                if (!chunk)
                    break; // unloaded reads as air: the rest stays open
                if (chunk->isEmpty())
                    continue;
                const i32 yStart = k == 0 ? M : 0;
                const bool uniform = chunk->isUniform();
                if (!uniform)
                    chunk->copyTo(dense);
                for (i32 z = z0; z < z1; ++z) {
                    for (i32 x = x0; x < x1; ++x) {
                        u8& flag = r.skyOpen[LightRegion::column(x + dx * kChunkSize, z + dz * kChunkSize)];
                        if (!flag)
                            continue;
                        for (i32 y = yStart; y < kChunkSize; ++y) {
                            const BlockId b = uniform ? chunk->get(0u) : dense[localIndex(x, y, z)];
                            if (b < reg.size() && reg.isOpaque(b)) {
                                flag = 0;
                                --open;
                                break;
                            }
                        }
                    }
                }
            }
        }
    }
    return r;
}

} // namespace dc::world
