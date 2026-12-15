// creature_gallery: draws every creature in the catalog on a small grass
// stage with the real Vulkan renderer (offscreen) and writes PNGs: a lineup
// and a close-up per creature. For reviewing models and animation without
// running the game.
//
//   creature_gallery [--out DIR] [--size WxH] [--anim idle|walk|...] [--time SECONDS] [--frames N] [--farm]

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/core/log.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/creatures/steering.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/world.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"

using namespace dc;

namespace {

struct Args {
    std::filesystem::path out = "creature_gallery";
    u32 width = 1280, height = 720;
    creatures::Anim anim = creatures::Anim::Idle;
    f32 time = 0.6f;
    u32 frames = 0; // > 0: also write an animated lineup, frame_NNN.png, 15 fps
    bool farm = false; // instead: one farm.png of husbandry (wool colours, babies, shorn, sitting pets)
};

bool parse(int argc, char** argv, Args& a) {
    static constexpr std::pair<std::string_view, creatures::Anim> kAnims[] = {
        {"idle", creatures::Anim::Idle}, {"walk", creatures::Anim::Walk}, {"run", creatures::Anim::Run},
        {"swim", creatures::Anim::Swim}, {"fly", creatures::Anim::Fly},   {"hop", creatures::Anim::Hop},
        {"graze", creatures::Anim::Graze}, {"hide", creatures::Anim::Hide}, {"talk", creatures::Anim::Talk}};
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        const std::string_view v = i + 1 < argc ? argv[i + 1] : "";
        if (k == "--out") {
            a.out = std::string(v);
            ++i;
        } else if (k == "--size") {
            const usize x = v.find('x');
            if (x == std::string_view::npos)
                return false;
            std::from_chars(v.data(), v.data() + x, a.width);
            std::from_chars(v.data() + x + 1, v.data() + v.size(), a.height);
            ++i;
        } else if (k == "--anim") {
            bool found = false;
            for (const auto& [name, anim] : kAnims)
                if (name == v) {
                    a.anim = anim;
                    found = true;
                }
            if (!found)
                return false;
            ++i;
        } else if (k == "--frames") {
            std::from_chars(v.data(), v.data() + v.size(), a.frames);
            ++i;
        } else if (k == "--farm") {
            a.farm = true;
        } else if (k == "--time") {
            a.time = std::stof(std::string(v));
            ++i;
        } else {
            return false;
        }
    }
    return a.width > 0 && a.height > 0;
}

// Default pose for a creature in the lineup: swimmers swim, fliers fly.
creatures::Anim animFor(const creatures::ArchetypeDesc& a, creatures::Anim requested) {
    if (a.locomotion == creatures::Locomotion::Swimmer)
        return creatures::Anim::Swim;
    if (a.locomotion == creatures::Locomotion::Flier)
        return creatures::Anim::Fly;
    if (requested == creatures::Anim::Walk && a.locomotion == creatures::Locomotion::Hopper)
        return creatures::Anim::Hop;
    return requested;
}

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parse(argc, argv, args)) {
        DC_LOG_ERROR("usage: creature_gallery [--out DIR] [--size WxH] [--anim NAME] [--time S]");
        return EXIT_FAILURE;
    }
    render::OffscreenDesc desc;
    desc.width = args.width;
    desc.height = args.height;
    desc.renderer.maxChunks = 256;
    desc.renderer.meshArenaBytes = 16ull << 20;
    auto r = render::createOffscreenRenderer(desc);
    if (!r) {
        DC_LOG_ERROR("no Vulkan 1.3 device (or built without DC_WITH_VULKAN)");
        return EXIT_FAILURE;
    }

    // A grass stage with a sand strip at the front.
    world::BlockRegistry blocks;
    const game::GameBlocks gb = game::registerGameBlocks(blocks);
    r->loadBlockTextures(blocks.textureNames(), fs::executableDir() / "assets" / "textures" / "blocks");
    world::World w(blocks);
    for (i32 cz = -2; cz < 2; ++cz)
        for (i32 cx = -2; cx < 2; ++cx) {
            world::ChunkData ground(gb.core.dirt);
            for (i32 z = 0; z < 32; ++z)
                for (i32 x = 0; x < 32; ++x)
                    ground.set(ivec3(x, 31, z), gb.core.grass);
            w.insertChunk(world::ChunkCoord(cx, -1, cz), std::move(ground));
            w.insertChunk(world::ChunkCoord(cx, 0, cz), world::ChunkData(world::kAir));
        }
    for (i32 x = -20; x < 20; ++x)
        for (i32 z = 2; z < 6; ++z)
            w.setBlock(ivec3(x, -1, z), gb.core.sand);
    for (i32 x = -20; x < 20; x += 7) { // a few trees' worth of logs as backdrop
        for (i32 y = 0; y < 4; ++y)
            w.setBlock(ivec3(x, y, -8), gb.surface.oakLog);
        for (i32 dx = -1; dx <= 1; ++dx)
            for (i32 dz = -1; dz <= 1; ++dz)
                w.setBlock(ivec3(x + dx, 4, -8 + dz), gb.surface.oakLeaves);
    }
    std::vector<world::ChunkCoord> dirty;
    w.drainDirty(dirty);
    w.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
        r->upload(c, meshing::meshChunk(w.gatherNeighborhood(c), blocks));
    });

    // Lineup: two rows, spaced by size.
    const creatures::Catalog& catalog = creatures::defaultCatalog();
    std::vector<creatures::PosedBox> posed;
    std::vector<vec3> spots;
    std::vector<creatures::ArchetypeId> ids;
    const usize n = catalog.size() - 1;
    const usize perRow = (n + 1) / 2;
    for (usize i = 0; i < n; ++i) {
        const auto id = static_cast<creatures::ArchetypeId>(i + 1);
        const creatures::ArchetypeDesc& a = catalog.get(id);
        const usize row = i / perRow, col = i % perRow;
        vec3 at(static_cast<f32>(col) * 1.6f - static_cast<f32>(perRow) * 0.8f + 0.8f, 0.0f,
                row == 0 ? -2.5f : 0.5f);
        if (a.locomotion == creatures::Locomotion::Swimmer || a.locomotion == creatures::Locomotion::Flier)
            at.y = 0.6f;
        spots.push_back(at);
        ids.push_back(id);
    }
    // Per-figure extras (the farm scene): colour, age, shorn, pose.
    struct Extra {
        u8 variant = 0;
        f32 growth = 1.0f;
        bool sheared = false;
        bool sit = false;
        bool heart = false;
    };
    std::vector<Extra> extras(ids.size());
    if (args.farm) {
        ids.clear();
        spots.clear();
        extras.clear();
        auto put = [&](const char* name, vec3 at, Extra e = {}) {
            ids.push_back(*catalog.find(name));
            spots.push_back(at);
            extras.push_back(e);
        };
        for (u8 c = 0; c < 8; ++c) // a flock in every wool colour
            put("sheep", vec3(-5.6f + c * 1.0f, 0.0f, -2.8f + (c % 2) * 0.5f), {c});
        put("sheep", vec3(2.8f, 0.0f, -2.2f), {0, 1.0f, true});    // shorn
        put("sheep", vec3(3.6f, 0.0f, -1.4f), {0, 0.0f});          // lamb
        put("cow", vec3(-4.0f, 0.0f, 0.4f), {0, 1.0f, false, false, true});
        put("cow", vec3(-2.6f, 0.0f, 0.9f), {1, 1.0f, false, false, true});
        put("cow", vec3(-1.4f, 0.0f, 1.4f), {2, 0.1f});            // calf
        put("fox", vec3(0.0f, 0.0f, 1.2f), {0, 1.0f, false, true}); // pets sitting
        put("cat", vec3(0.9f, 0.0f, 1.5f), {1, 1.0f, false, true});
        put("cat", vec3(1.6f, 0.0f, 1.1f), {2, 0.2f});             // kitten
        put("chicken", vec3(2.6f, 0.0f, 0.9f));
        put("chicken", vec3(3.1f, 0.0f, 1.5f), {0, 0.0f});         // chick
        put("duck", vec3(3.9f, 0.0f, 0.7f));
        put("rabbit", vec3(4.6f, 0.0f, 1.4f), {0, 0.0f});          // kit
    }
    std::vector<render::EntityBox> boxes;
    auto poseAll = [&](f32 time) {
        posed.clear();
        for (usize i = 0; i < ids.size(); ++i) {
            const creatures::ArchetypeDesc& a = catalog.get(ids[i]);
            const Extra& x = extras[i];
            creatures::PoseInput p;
            p.position = spots[i];
            p.yaw = 3.14159f - 0.5f; // facing the camera (+Z), turned a little
            p.anim = x.sit ? creatures::Anim::Sit : animFor(a, args.anim);
            p.variant = x.variant;
            p.growth = x.growth;
            p.sheared = x.sheared;
            const usize first = posed.size();
            p.time = time + static_cast<f32>(i) * 0.3f;
            p.walkPhase = time * 7.0f;
            creatures::poseModel(a.model, p, posed);
            if (x.heart) { // ready to breed: the in-game heart above the head
                f32 top = 0.0f;
                for (usize b = first; b < posed.size(); ++b)
                    top = std::max(top, posed[b].center.y + posed[b].halfExtents.y);
                creatures::PosedBox h;
                h.center = vec3(spots[i].x, top + 0.35f, spots[i].z);
                h.halfExtents = vec3(0.09f);
                h.color = 0xFF5A4AE8u;
                h.emissive = 0.6f;
                posed.push_back(h);
            }
        }
        boxes.clear();
        for (const creatures::PosedBox& b : posed)
            boxes.push_back({b.rotation, b.center, b.color, b.halfExtents, b.emissive});
        r->setEntityBoxes(boxes);
    };
    poseAll(args.time);

    std::filesystem::create_directories(args.out);
    const uvec2 size(args.width, args.height);
    auto shoot = [&](vec3 eye, vec3 target, const std::string& name) {
        render::View v = render::makeLookAtView(eye, target, {}, size, 128.0f);
        v.drawCrosshair = false;
        for (int i = 0; i < 2; ++i)
            r->render(std::span(&v, 1));
        std::vector<u8> px;
        uvec2 got{0};
        if (!r->readback(px, got) || !render::writePng(args.out / name, got.x, got.y, px))
            DC_LOG_ERROR("failed to write {}", name);
    };
    if (args.farm) {
        shoot(vec3(-0.4f, 2.6f, 5.4f), vec3(-0.4f, 0.2f, -0.8f), "farm.png");
        shoot(vec3(1.8f, 0.9f, 3.4f), vec3(0.8f, 0.3f, 1.3f), "pets.png");
        DC_LOG_INFO("wrote farm.png to {}", args.out.string());
        return EXIT_SUCCESS;
    }
    const f32 width = static_cast<f32>(perRow) * 1.6f;
    shoot(vec3(0.0f, 2.2f, width * 0.45f), vec3(0.0f, 0.3f, -1.0f), "lineup.png");
    for (usize i = 0; i < n; ++i) {
        const creatures::ArchetypeDesc& a = catalog.get(static_cast<creatures::ArchetypeId>(i + 1));
        const f32 s = std::max(0.6f, a.height * 1.6f + 0.5f);
        const vec3 c = spots[i] + vec3(0.0f, a.height * 0.5f, 0.0f);
        const vec3 front = creatures::forwardOf(3.14159f - 0.5f);
        shoot(c + front * (s * 1.1f) + vec3(0.0f, s * 0.35f, 0.0f), c, std::format("{:02}_{}.png", i + 1, a.name));
        if (a.locomotion == creatures::Locomotion::Swimmer) { // fish read best side on
            const vec3 side = creatures::forwardOf(3.14159f - 0.5f + 1.45f);
            shoot(c + side * (s * 1.1f) + vec3(0.0f, s * 0.2f, 0.0f), c,
                  std::format("{:02}_{}_side.png", i + 1, a.name));
        }
    }
    poseAll(args.time);
    for (u32 f = 0; f < args.frames; ++f) {
        poseAll(args.time + static_cast<f32>(f) / 15.0f);
        shoot(vec3(0.0f, 2.2f, width * 0.45f), vec3(0.0f, 0.3f, -1.0f), std::format("frame_{:03}.png", f));
    }
    DC_LOG_INFO("wrote {} images to {}", n + 1 + args.frames, args.out.string());
    return EXIT_SUCCESS;
}
