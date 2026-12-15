// dc_biome_shot: renders a generated biome offscreen, with trees, plants and
// towns, to look at the surface biomes. Developer tool; uses renderer internals.
//
//   dc_biome_shot [--seed N] [--biome NAME] [--at X,Z] [--eye X,Y,Z --look X,Y,Z]
//                 [--radius CHUNKS] [--no-tint] [--size WxH] [--out shot.png] [--textures DIR] [--farm]
//                 [--structure KIND]
//
// --biome searches outward from --at (default 0,0) for the nearest column of
// that biome (names as worldgen::toString: meadow, cherry_grove, badlands...)
// whose surroundings are mostly the same biome, and frames it from above.
// --farm lays a small farm at the focus: a water channel between farmland
// rows of every crop at every growth stage (docs/farming.md), melon and
// pumpkin stems with their fruit and sugar cane by the water (docs/food.md).
// --structure KIND (dungeon, mineshaft, ruin, catacomb) frames the nearest
// structure of that kind to --at from inside (docs/structures.md). Chunks are
// meshed without light, so rooms underground show fully lit. --structure
// fortress frames the nearest hell fortress from one of its bridges, and
// --structure lair the Hollow King's hall from its east gate (docs/hell.md).

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <string>
#include <string_view>

#include "blocks.hpp"
#include "climate_tint.hpp"
#include "dc/core/log.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/world.hpp"
#include "dc/worldgen/generator.hpp"
#include "nature_features.hpp"
#include "hell.hpp"
#include "structures.hpp"
#include "atmosphere.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"
#include "towns.hpp"

using namespace dc;

namespace {

struct Args {
    u64 seed = 1;
    std::string biome;
    ivec2 at{0, 0};
    bool hasEye = false;
    vec3 eye{0.0f}, look{0.0f};
    i32 radius = 5;
    bool tint = true;
    u32 width = 960, height = 540;
    std::string out = "biome.png";
    std::string textures;
    bool farm = false;
    std::string structure;
};

bool parseVec(std::string_view s, f32* out, int n) {
    for (int i = 0; i < n; ++i) {
        const auto comma = s.find(',');
        const std::string part(s.substr(0, comma));
        out[i] = std::strtof(part.c_str(), nullptr);
        if (comma == std::string_view::npos)
            return i == n - 1;
        s.remove_prefix(comma + 1);
    }
    return true;
}

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? argv[++i] : ""; };
        f32 v[3];
        if (k == "--seed") {
            a.seed = std::strtoull(std::string(next()).c_str(), nullptr, 0);
        } else if (k == "--biome") {
            a.biome = std::string(next());
        } else if (k == "--at" && parseVec(next(), v, 2)) {
            a.at = ivec2(static_cast<i32>(v[0]), static_cast<i32>(v[1]));
        } else if (k == "--eye" && parseVec(next(), v, 3)) {
            a.eye = vec3(v[0], v[1], v[2]);
            a.hasEye = true;
        } else if (k == "--look" && parseVec(next(), v, 3)) {
            a.look = vec3(v[0], v[1], v[2]);
        } else if (k == "--radius") {
            a.radius = std::atoi(std::string(next()).c_str());
        } else if (k == "--structure") {
            a.structure = std::string(next());
        } else if (k == "--farm") {
            a.farm = true;
        } else if (k == "--no-tint") {
            a.tint = false;
        } else if (k == "--size") {
            const std::string s(next());
            a.width = static_cast<u32>(std::atoi(s.c_str()));
            a.height = static_cast<u32>(std::atoi(s.substr(s.find('x') + 1).c_str()));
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

// Nearest column (16 m grid) of the biome with at least 7 of 9 samples in a
// 48 m neighbourhood of the same biome, so the shot shows the biome itself.
bool findBiome(const worldgen::Generator& g, std::string_view name, ivec2 at, ivec2& found) {
    for (i32 ring = 0; ring < 300; ++ring)
        for (i32 dz = -ring; dz <= ring; ++dz)
            for (i32 dx = -ring; dx <= ring; ++dx) {
                if (std::max(std::abs(dx), std::abs(dz)) != ring)
                    continue;
                const ivec2 c = at + ivec2(dx, dz) * 16;
                if (worldgen::toString(g.biomeAt(c.x, c.y)) != name)
                    continue;
                int same = 0;
                for (i32 oz = -1; oz <= 1; ++oz)
                    for (i32 ox = -1; ox <= 1; ++ox)
                        same += worldgen::toString(g.biomeAt(c.x + ox * 24, c.y + oz * 24)) == name ? 1 : 0;
                if (same >= 8) {
                    found = c;
                    return true;
                }
            }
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
    auto towns = std::make_shared<game::TownPass>(reg);
    auto structures = std::make_shared<game::StructurePass>(reg, towns);
    gen.addFeaturePass(game::makeNatureFeatures(reg, game::worldReservedGround(towns, structures)));
    gen.addFeaturePass(towns);
    gen.addFeaturePass(structures);
    auto hell = std::make_shared<game::HellPass>(reg);
    gen.addFeaturePass(hell);

    ivec2 at = args.at;
    if (!args.biome.empty() && !findBiome(gen, args.biome, args.at, at)) {
        DC_LOG_ERROR("no {} found near {},{}", args.biome, args.at.x, args.at.y);
        return EXIT_FAILURE;
    }
    const ivec3 focus(at.x, gen.surfaceHeight(at.x, at.y), at.y);
    if (!args.hasEye) {
        const vec3 f = vec3(focus) + vec3(0.5f);
        args.eye = f + vec3(-26.0f, 0.0f, -26.0f);
        i32 top = focus.y;
        for (i32 s = 0; s <= 26; s += 2)
            top = std::max(top, gen.surfaceHeight(static_cast<i32>(f.x) - s, static_cast<i32>(f.z) - s));
        args.eye.y = static_cast<f32>(top) + 16.0f;
        args.look = f + vec3(10.0f, 0.0f, 10.0f);
    }
    if (args.farm && !args.hasEye) {
        args.eye = vec3(focus) + vec3(-3.0f, 7.0f, -4.5f);
        args.look = vec3(focus) + vec3(4.0f, 0.5f, 4.5f);
    }
    if (args.structure == "lair") {
        const sim::BossLair lair = hell->lair(gen.seed(), gen.params());
        const vec3 c = vec3(lair.centre) + vec3(0.5f, 1.0f, 0.5f);
        args.eye = c + vec3(lair.radius - 1.5f, 7.0f, 6.0f);
        args.look = c + vec3(-4.0f, 1.0f, -2.0f);
        args.hasEye = true;
        DC_LOG_INFO("lair at {},{},{}", lair.centre.x, lair.centre.y, lair.centre.z);
    } else if (args.structure == "fortress") {
        std::optional<game::FortressInfo> best;
        i64 bestD = 0;
        const ivec3 c(args.at.x, 0, args.at.y);
        const i32 top = gen.params().hellStart;
        for (game::FortressInfo& f : hell->fortressesIn(gen, ivec3(c.x - 800, top - 200, c.z - 800), ivec3(c.x + 800, top, c.z + 800))) {
            const i64 dx = f.origin.x - c.x, dz = f.origin.z - c.z;
            if (!best || dx * dx + dz * dz < bestD) {
                bestD = dx * dx + dz * dz;
                best = std::move(f);
            }
        }
        if (!best) {
            DC_LOG_ERROR("no fortress found near {},{}", args.at.x, args.at.y);
            return EXIT_FAILURE;
        }
        const vec3 o = vec3(best->origin) + vec3(0.5f);
        // From a corner of the keep's hall, toward the spawner and the far gate.
        args.eye = o + vec3(-6.5f, 6.0f, 6.5f);
        args.look = o + vec3(3.0f, 1.0f, -4.0f);
        args.hasEye = true;
        DC_LOG_INFO("fortress at {},{},{} ({} bridges, {} chests, {} spawners)", best->origin.x, best->origin.y,
                    best->origin.z, best->bridges, best->chests.size(), best->spawners.size());
    } else if (!args.structure.empty()) {
        // Nearest structure of the kind, framed from inside.
        std::optional<game::StructureInfo> best;
        i64 bestD = 0;
        const ivec3 c(args.at.x, 0, args.at.y);
        for (game::StructureInfo& st : structures->structuresIn(gen, c - ivec3(1500, 600, 1500), c + ivec3(1500, 200, 1500))) {
            if (args.structure != game::toString(st.kind))
                continue;
            const i64 dx = st.origin.x - c.x, dz = st.origin.z - c.z;
            if (!best || dx * dx + dz * dz < bestD) {
                bestD = dx * dx + dz * dz;
                best = std::move(st);
            }
        }
        if (!best) {
            DC_LOG_ERROR("no {} found near {},{}", args.structure, args.at.x, args.at.y);
            return EXIT_FAILURE;
        }
        const vec3 o = vec3(best->origin) + vec3(0.5f);
        switch (best->kind) {
        case game::StructureKind::Dungeon:
            args.look = vec3(best->spawners.empty() ? best->origin : best->spawners.front()) + vec3(0.5f);
            args.eye = vec3(best->lo) + vec3(1.6f, 4.2f, 1.6f);
            break;
        case game::StructureKind::Mineshaft:
            args.eye = o + vec3(-4.0f, 3.5f, 0.0f);
            args.look = o + vec3(20.0f, 1.5f, 0.0f);
            break;
        case game::StructureKind::Ruin:
            args.eye = o + vec3(-10.0f, 7.0f, -11.0f);
            args.look = o;
            break;
        case game::StructureKind::Catacomb: {
            const vec3 sp = vec3(best->spawners.empty() ? best->origin : best->spawners.front()) + vec3(0.5f);
            const vec3 back = glm::normalize(vec3(o.x - sp.x, 0.0f, o.z - sp.z));
            args.eye = sp + back * 3.8f + vec3(0.0f, 2.2f, 0.0f);
            args.look = sp + vec3(0.0f, 0.3f, 0.0f) - back * 3.0f;
            break;
        }
        case game::StructureKind::Shipwreck:
            // From off the bow quarter, a little above the deck.
            args.eye = o + vec3(-13.0f, 8.0f, -11.0f);
            args.look = o + vec3(0.0f, 3.0f, 0.0f);
            break;
        }
        args.hasEye = true;
        DC_LOG_INFO("{} at {},{},{} ({} chests, {} spawners)", args.structure, best->origin.x, best->origin.y,
                    best->origin.z, best->chests.size(), best->spawners.size());
    }
    DC_LOG_INFO("{} at {},{},{}; eye {:.1f},{:.1f},{:.1f}", args.biome.empty() ? "focus" : args.biome, focus.x,
                focus.y, focus.z, args.eye.x, args.eye.y, args.eye.z);

    world::World w(reg);
    const world::ChunkCoord centre = world::chunkOf(world::voxelAt(args.look));
    for (i32 y = -2; y <= 2; ++y)
        for (i32 z = -args.radius; z <= args.radius; ++z)
            for (i32 x = -args.radius; x <= args.radius; ++x) {
                const world::ChunkCoord c(centre.v + ivec3(x, y, z));
                w.insertChunk(c, gen.generate(c));
            }

    if (args.farm) {
        // Rows along +Z: wheat, carrots, a water channel, potatoes, glowberries
        // (two rows each); growth stages 0..3 along +X, two blocks per stage.
        const game::CropBlocks crops = game::registerCropBlocks(reg); // already registered: looks them up
        const world::BlockId farmland = reg.find("farmland").value_or(world::kInvalidBlock);
        const world::BlockId water = reg.find("water").value_or(world::kInvalidBlock);
        const std::array<const std::array<world::BlockId, game::kCropStages>*, 9> rows = {
            &crops.wheat, &crops.wheat, &crops.carrot, &crops.carrot, nullptr,
            &crops.potato, &crops.potato, &crops.glowberry, &crops.glowberry};
        const world::BlockId grass = reg.find("grass").value_or(world::kInvalidBlock);
        const world::BlockId dirt = reg.find("dirt").value_or(world::kInvalidBlock);
        for (i32 dz = -6; dz < 15; ++dz) // a level lawn around it, cleared of trees
            for (i32 dx = -6; dx < 14; ++dx)
                for (i32 dy = -4; dy < 24; ++dy)
                    w.setBlock(focus + ivec3(dx, dy, dz), dy < 0 ? dirt : dy == 0 ? grass : world::kAir);
        for (i32 dz = 0; dz < static_cast<i32>(rows.size()); ++dz)
            for (i32 dx = 0; dx < 8; ++dx) {
                const ivec3 g = focus + ivec3(dx, 0, dz);
                const auto* row = rows[static_cast<usize>(dz)];
                w.setBlock(g, row ? farmland : water);
                if (row)
                    w.setBlock(g + ivec3(0, 1, 0), (*row)[static_cast<usize>(dx / 2)]);
            }
        // Beyond them a melon row and a pumpkin row (stem stages 0..3 along +X,
        // fruit beside the ripe stems), and sugar cane 1..3 tall by the
        // channel's end on sand (docs/food.md).
        const game::PlantBlocks plants = game::registerPlantBlocks(reg); // already registered: looks them up
        const world::BlockId sand = reg.find("sand").value_or(world::kInvalidBlock);
        for (i32 dx = 0; dx < 8; ++dx) {
            const usize stage = static_cast<usize>(dx / 2);
            w.setBlock(focus + ivec3(dx, 0, 10), farmland);
            w.setBlock(focus + ivec3(dx, 1, 10), plants.melonStem[stage]);
            w.setBlock(focus + ivec3(dx, 0, 13), farmland);
            w.setBlock(focus + ivec3(dx, 1, 13), plants.pumpkinStem[stage]);
            if (stage == 3) {
                w.setBlock(focus + ivec3(dx, 1, 11), plants.melon);
                w.setBlock(focus + ivec3(dx, 1, 12), plants.pumpkin);
            }
        }
        for (i32 dx = -1; dx >= -3; --dx) {
            w.setBlock(focus + ivec3(dx, 0, 4), water);
            for (const i32 dz : {3, 5}) {
                w.setBlock(focus + ivec3(dx, 0, dz), sand);
                for (i32 k = 1; k <= -dx; ++k)
                    w.setBlock(focus + ivec3(dx, k, dz), plants.sugarCane);
            }
        }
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
    const std::filesystem::path texDir = args.textures.empty()
                                             ? std::filesystem::path(argv[0]).parent_path() / "assets/textures/blocks"
                                             : std::filesystem::path(args.textures);
    if (!r->loadBlockTextures(reg.textureNames(), texDir))
        DC_LOG_WARN("textures missing in {}", texDir.string());
    if (args.tint)
        r->setClimateTint(client::makeClimateTint(gen.climateField()));
    if (args.structure == "lair" || args.structure == "fortress") {
        // Chunks here are meshed without voxel light and deep hell keeps almost
        // no daylight, so the shot would be black: light it like a hell band
        // with daylight turned up (a layout view, not the in-game lighting).
        static render::AtmosphereBand band = render::defaultDepthBands()[5]; // "hell"
        band.daylight = 0.6f;
        band.sunColor = vec3(1.0f, 0.62f, 0.45f);
        band.fogDensity = 0.004f;
        band.fogStart = 0.4f;
        band.vignette = 0.3f;
        r->setDepthBands(std::span<const render::AtmosphereBand>(&band, 1));
    }

    w.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
        const meshing::MeshData m = meshing::meshChunk(w.gatherNeighborhood(c), reg);
        if (!m.empty())
            r->upload(c, m);
    });

    render::View v = render::makeLookAtView(args.eye, args.look, render::Viewport{}, {args.width, args.height},
                                            static_cast<f32>(args.radius * 32));
    v.drawCrosshair = false;
    for (int i = 0; i < 3; ++i)
        r->render(std::span<const render::View>(&v, 1));
    r->waitIdle();
    std::vector<u8> pixels;
    uvec2 size;
    if (!r->readback(pixels, size) || !render::writePng(args.out, size.x, size.y, pixels)) {
        DC_LOG_ERROR("could not write {}", args.out);
        return EXIT_FAILURE;
    }
    DC_LOG_INFO("wrote {}", args.out);
    return EXIT_SUCCESS;
}
