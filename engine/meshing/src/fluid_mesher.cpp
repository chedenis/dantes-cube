// Fluid surfaces. Per fluid voxel of the centre chunk:
//   * top: drawn unless the same fluid is above; each corner sits at the
//     average height (in eighths) of the up to four fluid cells sharing it,
//     or full height if any of them has the same fluid above, so neighbouring
//     tops meet exactly and flowing water slopes down smoothly;
//   * sides and bottom: drawn toward any cell that is neither the same fluid
//     nor opaque (air, glass, the other fluid), up to the corner heights.
// No greedy merging: fluid quads are a small share of a chunk, and corner
// heights differ cell to cell where it flows.

#include "fluid_mesher.hpp"

#include <algorithm>
#include <array>

#include "dc/core/profile.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/light.hpp"

namespace dc::meshing::detail {
namespace {

using world::BlockId;
using world::ChunkNeighborhood;
using world::Face;
using world::Fluid;

constexpr i32 kN = world::kChunkSize;

struct IdInfo {
    u8 fluid = 0;   // Fluid
    u8 height = 0;  // eighths when nothing of the same fluid is above
    u8 opaque = 0;
};

} // namespace

void meshFluids(const ChunkNeighborhood& n, const world::BlockRegistry& registry, std::vector<PackedVertex>& out) {
    // Per-id table, plus one entry (non-fluid, transparent) for ids outside the registry.
    const usize idCount = registry.size();
    BlockId minFluid = world::kInvalidBlock, maxFluid = 0;
    std::array<IdInfo, 256> small{};
    std::vector<IdInfo> big;
    IdInfo* info = small.data();
    if (idCount + 1 > small.size()) {
        big.resize(idCount + 1);
        info = big.data();
    }
    for (usize i = 0; i < idCount; ++i) {
        const world::BlockInfo& b = registry.info(static_cast<BlockId>(i));
        info[i].opaque = b.opaque ? 1 : 0;
        if (b.fluid == Fluid::None)
            continue;
        info[i].fluid = static_cast<u8>(b.fluid);
        info[i].height = world::fluidHeight8(b, false);
        minFluid = std::min(minFluid, static_cast<BlockId>(i));
        maxFluid = std::max(maxFluid, static_cast<BlockId>(i));
    }
    if (minFluid == world::kInvalidBlock)
        return;
    const u32 maxId = static_cast<u32>(idCount);

    // Cheap reject: most chunks hold no fluid at all.
    const BlockId* ids = n.blocks.data();
    bool any = false;
    for (i32 y = 0; y < kN && !any; ++y)
        for (i32 z = 0; z < kN; ++z) {
            const BlockId* row = ids + ChunkNeighborhood::index(0, y, z);
            u32 hit = 0;
            for (i32 x = 0; x < kN; ++x)
                hit |= static_cast<u32>(row[x] >= minFluid && row[x] <= maxFluid);
            if (hit) {
                any = true;
                break;
            }
        }
    if (!any)
        return;
    DC_PROFILE_ZONE();

    auto at = [&](i32 x, i32 y, i32 z) -> const IdInfo& { return info[std::min<u32>(n.at(x, y, z), maxId)]; };
    const world::TextureId texOf[3] = {0, registry.texture(registry.find("water").value_or(world::kAir), Face::PosY),
                                registry.texture(registry.find("lava").value_or(world::kAir), Face::PosY)};

    for (i32 y = 0; y < kN; ++y)
        for (i32 z = 0; z < kN; ++z)
            for (i32 x = 0; x < kN; ++x) {
                const IdInfo& c = at(x, y, z);
                if (c.fluid == 0)
                    continue;
                const u8 f = c.fluid;
                const bool fullAbove = at(x, y + 1, z).fluid == f;

                // Corner heights (eighths) for corners (0,0), (1,0), (1,1), (0,1) in (x, z).
                std::array<u32, 4> h{};
                if (fullAbove) {
                    h.fill(8);
                } else {
                    static constexpr i32 kCorner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                    for (u32 k = 0; k < 4; ++k) {
                        u32 sum = 0, cnt = 0;
                        bool full = false;
                        for (i32 dz = kCorner[k][1] - 1; dz <= kCorner[k][1]; ++dz)
                            for (i32 dx = kCorner[k][0] - 1; dx <= kCorner[k][0]; ++dx) {
                                const IdInfo& s = at(x + dx, y, z + dz);
                                if (s.fluid != f)
                                    continue;
                                if (at(x + dx, y + 1, z + dz).fluid == f)
                                    full = true;
                                sum += s.height;
                                ++cnt;
                            }
                        h[k] = full ? 8u : (sum + cnt / 2) / cnt; // cnt >= 1: the cell itself
                    }
                }

                const world::TextureId tex = texOf[f];
                const u32 x8 = static_cast<u32>(x) * 8, y8 = static_cast<u32>(y) * 8, z8 = static_cast<u32>(z) * 8;
                // Planar quads: the shader derives uvs from the position on the face plane.
                // Light: the brighter of the fluid cell and the cell the face
                // looks into, per channel (lava's own emission lights it).
                const u8 own = n.lightAt(x, y, z);
                auto quad = [&](Face face, std::array<std::array<u32, 3>, 4> p) {
                    const ivec3 d = world::faceNormal(face);
                    const u8 side = n.lightAt(x + d.x, y + d.y, z + d.z);
                    const u32 sky = std::max(world::skyLightOf(own), world::skyLightOf(side));
                    const u32 block = std::max(world::blockLightOf(own), world::blockLightOf(side));
                    const u32 bits = ((15u - sky) << 23) | (block << 27);
                    for (u32 k = 0; k < 4; ++k) {
                        PackedVertex v = PackedVertex::makePlanar(p[k][0], p[k][1], p[k][2], face, 3, tex, false);
                        v.word0 |= bits;
                        out.push_back(v);
                    }
                };
                auto shows = [&](i32 nx, i32 ny, i32 nz) {
                    const IdInfo& s = at(nx, ny, nz);
                    return s.fluid != f && !s.opaque;
                };

                // Top (also under an opaque block when the fluid is not full height).
                const IdInfo& above = at(x, y + 1, z);
                if (!fullAbove && (!above.opaque || h[0] + h[1] + h[2] + h[3] < 32))
                    quad(Face::PosY,
                         {{{x8, y8 + h[0], z8}, {x8, y8 + h[3], z8 + 8}, {x8 + 8, y8 + h[2], z8 + 8},
                           {x8 + 8, y8 + h[1], z8}}});
                if (shows(x, y - 1, z))
                    quad(Face::NegY, {{{x8, y8, z8}, {x8 + 8, y8, z8}, {x8 + 8, y8, z8 + 8}, {x8, y8, z8 + 8}}});
                // Sides: bottom edge at y, top edge at the two corner heights on that side.
                if (shows(x + 1, y, z))
                    quad(Face::PosX,
                         {{{x8 + 8, y8, z8}, {x8 + 8, y8 + h[1], z8}, {x8 + 8, y8 + h[2], z8 + 8},
                           {x8 + 8, y8, z8 + 8}}});
                if (shows(x - 1, y, z))
                    quad(Face::NegX,
                         {{{x8, y8, z8 + 8}, {x8, y8 + h[3], z8 + 8}, {x8, y8 + h[0], z8}, {x8, y8, z8}}});
                if (shows(x, y, z + 1))
                    quad(Face::PosZ,
                         {{{x8 + 8, y8, z8 + 8}, {x8 + 8, y8 + h[2], z8 + 8}, {x8, y8 + h[3], z8 + 8},
                           {x8, y8, z8 + 8}}});
                if (shows(x, y, z - 1))
                    quad(Face::NegZ,
                         {{{x8, y8, z8}, {x8, y8 + h[0], z8}, {x8 + 8, y8 + h[1], z8}, {x8 + 8, y8, z8}}});
            }
}

} // namespace dc::meshing::detail
