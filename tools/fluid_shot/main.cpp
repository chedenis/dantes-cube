// dc_fluid_shot: renders generated terrain around a spot offscreen, to look at
// oceans, reefs, lakes and lava (and optionally pour fluid and let the
// server's flow sim run). Developer tool; uses renderer and sim internals.
//
//   dc_fluid_shot [--seed N] [--find ocean|reef|lake|lava|cavelava] [--at X,Z]
//                 [--eye X,Y,Z --look X,Y,Z] [--under] [--radius CHUNKS]
//                 [--pour X,Y,Z,water|lava --ticks N] [--size WxH] [--out shot.png]
//
// --find searches outward from --at (default 0,0) for the feature and frames it.
// wateredge: surface water with open air beside it over ground (a lake side
// standing above its bank); logs a height map and the columns beside it.
// --under puts the camera 2 m below the sea surface (underwater fog).

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "blocks.hpp"
#include "dc/core/log.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/fluid.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"
#include "fluid_sim.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"

using namespace dc;

namespace {

struct Args {
    u64 seed = 0xDA17E5C0BEull;
    std::string find;
    ivec2 at{0, 0};
    bool hasEye = false;
    vec3 eye{0.0f}, look{0.0f};
    bool under = false;
    i32 radius = 5;
    bool pour = false;
    ivec3 pourAt{0};
    world::Fluid pourFluid = world::Fluid::Water;
    u32 ticks = 0;
    u32 width = 1280, height = 720;
    std::string out = "fluid_shot.png";
    std::string textures;
};

bool parseFloats(std::string_view s, f32* out, int n) {
    for (int i = 0; i < n; ++i) {
        const usize comma = s.find(',');
        const std::string part(s.substr(0, comma));
        char* end = nullptr;
        out[i] = std::strtof(part.c_str(), &end);
        if (end == part.c_str())
            return false;
        if (comma == std::string_view::npos)
            return i == n - 1;
        s = s.substr(comma + 1);
    }
    return true;
}

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        f32 v[4];
        if (k == "--seed") {
            const std::string_view s = next();
            std::from_chars(s.data(), s.data() + s.size(), a.seed);
        } else if (k == "--find") {
            a.find = std::string(next());
        } else if (k == "--at") {
            if (!parseFloats(next(), v, 2))
                return false;
            a.at = ivec2(static_cast<i32>(v[0]), static_cast<i32>(v[1]));
        } else if (k == "--eye") {
            if (!parseFloats(next(), v, 3))
                return false;
            a.eye = vec3(v[0], v[1], v[2]);
            a.hasEye = true;
        } else if (k == "--look") {
            if (!parseFloats(next(), v, 3))
                return false;
            a.look = vec3(v[0], v[1], v[2]);
        } else if (k == "--under") {
            a.under = true;
        } else if (k == "--radius") {
            a.radius = std::atoi(std::string(next()).c_str());
        } else if (k == "--pour") {
            const std::string s(next());
            const usize last = s.rfind(',');
            if (last == std::string::npos || !parseFloats(std::string_view(s).substr(0, last), v, 3))
                return false;
            a.pour = true;
            a.pourAt = ivec3(static_cast<i32>(v[0]), static_cast<i32>(v[1]), static_cast<i32>(v[2]));
            a.pourFluid = s.substr(last + 1) == "lava" ? world::Fluid::Lava : world::Fluid::Water;
        } else if (k == "--ticks") {
            a.ticks = static_cast<u32>(std::atoi(std::string(next()).c_str()));
        } else if (k == "--size") {
            const std::string s(next());
            if (std::sscanf(s.c_str(), "%ux%u", &a.width, &a.height) != 2)
                return false;
        } else if (k == "--out") {
            a.out = std::string(next());
        } else if (k == "--textures") {
            a.textures = std::string(next());
        } else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
    }
    return true;
}

// Searches columns outward from `at` for the feature; returns a voxel on it.
bool findFeature(const worldgen::Generator& g, const world::BlockRegistry& reg, std::string_view what, ivec2 at,
                 ivec3& found) {
    const worldgen::WorldgenBlocks& x = g.worldgenBlocks();
    const i32 sea = g.params().seaLevel;
    for (i32 ring = 0; ring < 60; ++ring)
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != ring)
                    continue;
                const ivec2 c = at + ivec2(dx, dz) * 16;
                const i32 h = g.surfaceHeight(c.x, c.y);
                if (what == "ocean" && h < sea - 6) {
                    found = ivec3(c.x, sea, c.y);
                    return true;
                }
                if (what == "reef" || what == "lake" || what == "lava") {
                    const world::ChunkCoord cc = world::chunkOf(ivec3(c.x, h, c.y));
                    const world::ChunkData chunk = g.generate(cc);
                    for (u32 i = 0; i < world::kChunkVolume; ++i) {
                        const world::BlockId b = chunk.get(i);
                        const ivec3 p = cc.origin() + world::localFromIndex(i);
                        const bool hit = (what == "reef" && (b == x.coralFan[0] || b == x.coralFan[1] || b == x.coralFan[2] ||
                                                             b == x.coralFan[3])) ||
                                         (what == "lake" && b == x.water && p.y > sea) ||
                                         (what == "lava" && b == x.lava && p.y > sea);
                        if (hit) {
                            found = p;
                            return true;
                        }
                    }
                }
                if (what == "wateredge") {
                    // A surface water cell beside open air over ground: its side
                    // face stands above the bank.
                    const world::ChunkCoord cc = world::chunkOf(ivec3(c.x, h, c.y));
                    const world::ChunkData chunk = g.generate(cc);
                    auto get = [&](ivec3 l) -> world::BlockId {
                        return chunk.get(world::localIndex(l));
                    };
                    for (i32 y = 1; y < world::kChunkSize - 1; ++y)
                        for (i32 z = 1; z < world::kChunkSize - 1; ++z)
                            for (i32 xx = 1; xx < world::kChunkSize - 1; ++xx) {
                                const ivec3 l(xx, y, z);
                                if (get(l) != x.water || get(l + ivec3(0, 1, 0)) != world::kAir)
                                    continue;
                                for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)})
                                    if (get(l + d) == world::kAir && reg.info(get(l + d - ivec3(0, 1, 0))).opaque) {
                                        found = cc.origin() + l;
                                        DC_LOG_INFO("water edge at {},{},{} toward {},{}", found.x, found.y, found.z, d.x, d.z);
                                        return true;
                                    }
                            }
                }
                if (what == "cavelava") {
                    for (i32 cy = -2; cy >= -8; --cy) {
                        const world::ChunkData chunk = g.generate(world::ChunkCoord(c.x >> 5, cy, c.y >> 5));
                        for (u32 i = 0; i < world::kChunkVolume; i += 7)
                            if (chunk.get(i) == x.lava) {
                                found = world::ChunkCoord(c.x >> 5, cy, c.y >> 5).origin() + world::localFromIndex(i);
                                return true;
                            }
                    }
                }
            }
    (void)reg;
    return false;
}

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parse(argc, argv, args))
        return EXIT_FAILURE;

    world::BlockRegistry reg;
    game::registerGameBlocks(reg);
    worldgen::Generator gen(reg, worldgen::Seed{args.seed});

    ivec3 focus(args.at.x, gen.surfaceHeight(args.at.x, args.at.y), args.at.y);
    if (!args.find.empty() && !findFeature(gen, reg, args.find, args.at, focus)) {
        DC_LOG_ERROR("no {} found near {},{}", args.find, args.at.x, args.at.y);
        return EXIT_FAILURE;
    }
    if (!args.hasEye) {
        const f32 sea = static_cast<f32>(gen.params().seaLevel);
        const vec3 f = vec3(focus) + vec3(0.5f);
        if (args.under) {
            args.eye = vec3(f.x - 10.0f, sea - 2.0f, f.z - 10.0f);
            args.look = vec3(f.x + 6.0f, f.y - 2.0f, f.z + 6.0f);
        } else if (args.find == "cavelava") {
            args.eye = f + vec3(-8.0f, 4.0f, -8.0f);
            args.look = f;
        } else {
            args.eye = f + vec3(-14.0f, 9.0f, -14.0f);
            const f32 ground = static_cast<f32>(gen.surfaceHeight(static_cast<i32>(args.eye.x), static_cast<i32>(args.eye.z)));
            args.eye.y = std::max(args.eye.y, ground + 6.0f);
            args.look = f;
        }
    }
    DC_LOG_INFO("focus {},{},{}; eye {:.1f},{:.1f},{:.1f}", focus.x, focus.y, focus.z, args.eye.x, args.eye.y,
                args.eye.z);

    // World around the eye.
    world::World w(reg);
    const world::ChunkCoord centre = world::chunkOf(world::voxelAt(args.eye));
    for (i32 y = -2; y <= 2; ++y)
        for (i32 z = -args.radius; z <= args.radius; ++z)
            for (i32 x = -args.radius; x <= args.radius; ++x) {
                const world::ChunkCoord c(centre.v + ivec3(x, y, z));
                w.insertChunk(c, gen.generate(c));
            }

    if (args.find == "wateredge") {
        // Map around the edge: highest non-air block per column, W = water.
        for (i32 z = focus.z - 6; z <= focus.z + 6; ++z) {
            std::string row;
            for (i32 x = focus.x - 6; x <= focus.x + 6; ++x) {
                i32 y = focus.y + 8;
                while (y > focus.y - 8 && w.getBlock(ivec3(x, y, z)) == world::kAir)
                    --y;
                const bool water = reg.info(w.getBlock(ivec3(x, y, z))).fluid != world::Fluid::None;
                row += std::format("{}{:+3d} ", water ? 'W' : '.', y - focus.y);
            }
            DC_LOG_INFO("z{:+3d} {}", z - focus.z, row);
        }
        for (const ivec3 d : {ivec3(1, 0, 0), ivec3(-1, 0, 0), ivec3(0, 0, 1), ivec3(0, 0, -1)}) {
            std::string col;
            for (i32 y = focus.y - 3; y <= focus.y + 2; ++y)
                col += std::format("{} ", reg.info(w.getBlock(focus + d + ivec3(0, y - focus.y, 0))).name);
            DC_LOG_INFO("beside {},{}: {} (generator height {})", d.x, d.z, col, gen.surfaceHeight(focus.x + d.x, focus.z + d.z));
        }
    }

    if (args.pour) {
        const world::FluidBlocks fb = world::findFluidBlocks(reg);
        sim::FluidSim fluids(reg);
        w.setBlock(args.pourAt, fb.of(args.pourFluid).source);
        fluids.onBlockChanged(w, args.pourAt, 0);
        std::vector<net::BlockEdit> edits;
        u32 steps = 0;
        for (net::Tick t = 1; t <= args.ticks; ++t)
            steps += fluids.step(w, t, 4096, edits);
        DC_LOG_INFO("poured at {},{},{}: {} ticks, {} cell steps, {} edits, {} pending", args.pourAt.x, args.pourAt.y,
                    args.pourAt.z, args.ticks, steps, edits.size(), fluids.pending());
    }

    render::OffscreenDesc desc;
    desc.width = args.width;
    desc.height = args.height;
    desc.renderer.maxChunks = 16384;
    desc.renderer.meshArenaBytes = 256ull << 20;
    auto r = render::createOffscreenRenderer(desc);
    if (!r) {
        DC_LOG_ERROR("no Vulkan 1.3 device");
        return EXIT_FAILURE;
    }
    std::filesystem::path texDir = args.textures.empty()
                                       ? std::filesystem::path(argv[0]).parent_path() / "assets/textures/blocks"
                                       : std::filesystem::path(args.textures);
    if (!r->loadBlockTextures(reg.textureNames(), texDir))
        DC_LOG_WARN("textures missing in {}", texDir.string());

    u64 fluidQuads = 0;
    w.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
        const meshing::MeshData m = meshing::meshChunk(w.gatherNeighborhood(c), reg);
        fluidQuads += m.translucentQuadCount();
        if (!m.empty())
            r->upload(c, m);
    });

    render::View v = render::makeLookAtView(args.eye, args.look, render::Viewport{}, {args.width, args.height},
                                            static_cast<f32>(args.radius * 32));
    v.drawCrosshair = false;
    const ivec3 cell = world::voxelAt(args.eye);
    const world::BlockInfo& info = reg.info(w.getBlock(cell));
    if (info.fluid == world::Fluid::Water) {
        v.fogColor = vec3(0.02f, 0.10f, 0.20f);
        v.fogDistance = 24.0f;
    } else if (info.fluid == world::Fluid::Lava) {
        v.fogColor = vec3(0.80f, 0.22f, 0.02f);
        v.fogDistance = 2.0f;
    }
    for (int i = 0; i < 3; ++i)
        r->render(std::span<const render::View>(&v, 1));
    r->waitIdle();
    std::vector<u8> pixels;
    uvec2 size;
    if (!r->readback(pixels, size) || !render::writePng(args.out, size.x, size.y, pixels)) {
        DC_LOG_ERROR("could not write {}", args.out);
        return EXIT_FAILURE;
    }
    DC_LOG_INFO("wrote {} ({} fluid quads, {} validation messages)", args.out, fluidQuads, r->validationMessageCount());
    return EXIT_SUCCESS;
}
