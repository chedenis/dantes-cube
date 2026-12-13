// avatar_gallery: draws the player avatar (game/assets/models) on a small
// grass stage with the real Vulkan renderer (offscreen) and writes PNGs: a
// turnaround (front, side, back, walking) and, with --frames, a walk cycle.
// For reviewing a new avatar model without running the game. With the
// townsfolk models (game/assets/models/townsfolk) next to it, also a lineup of
// the player and every townsfolk with chickens, and with --frames a walk cycle
// of the whole town.
//
//   avatar_gallery [--model FILE.glb] [--out DIR] [--size WxH] [--frames N]

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>

#include "avatar.hpp"
#include "figures.hpp"
#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "dc/core/log.hpp"
#include "dc/meshing/mesher.hpp"
#include "dc/world/world.hpp"
#include "render_internal.hpp"
#include "test_scene.hpp"

using namespace dc;

int main(int argc, char** argv) {
    std::filesystem::path model = fs::executableDir() / "assets" / "models" / "my_dude.glb";
    std::filesystem::path out = "avatar_gallery";
    u32 width = 1280, height = 720, frames = 0;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view k = argv[i], v = argv[i + 1];
        if (k == "--model")
            model = std::string(v);
        else if (k == "--out")
            out = std::string(v);
        else if (k == "--frames")
            std::from_chars(v.data(), v.data() + v.size(), frames);
        else if (k == "--size") {
            const usize x = v.find('x');
            if (x == std::string_view::npos)
                return EXIT_FAILURE;
            std::from_chars(v.data(), v.data() + x, width);
            std::from_chars(v.data() + x + 1, v.data() + v.size(), height);
        } else {
            DC_LOG_ERROR("usage: avatar_gallery [--model FILE.glb] [--out DIR] [--size WxH] [--frames N]");
            return EXIT_FAILURE;
        }
    }

    render::OffscreenDesc desc;
    desc.width = width;
    desc.height = height;
    desc.renderer.maxChunks = 256;
    desc.renderer.meshArenaBytes = 16ull << 20;
    auto r = render::createOffscreenRenderer(desc);
    if (!r) {
        DC_LOG_ERROR("no Vulkan 1.3 device (or built without DC_WITH_VULKAN)");
        return EXIT_FAILURE;
    }
    world::BlockRegistry blocks;
    const game::GameBlocks gb = game::registerGameBlocks(blocks);
    r->loadBlockTextures(blocks.textureNames(), fs::executableDir() / "assets" / "textures" / "blocks");
    world::World w(blocks);
    for (i32 cz = -2; cz < 2; ++cz)
        for (i32 cx = -3; cx < 3; ++cx) {
            world::ChunkData ground(gb.core.dirt);
            for (i32 z = 0; z < 32; ++z)
                for (i32 x = 0; x < 32; ++x)
                    ground.set(ivec3(x, 31, z), gb.core.grass);
            w.insertChunk(world::ChunkCoord(cx, -1, cz), std::move(ground));
            w.insertChunk(world::ChunkCoord(cx, 0, cz), world::ChunkData(world::kAir));
        }
    for (i32 x = -18; x < 18; x += 6) { // trees as a backdrop
        for (i32 y = 0; y < 4; ++y)
            w.setBlock(ivec3(x, y, -7), gb.surface.oakLog);
        for (i32 dx = -1; dx <= 1; ++dx)
            for (i32 dz = -1; dz <= 1; ++dz)
                w.setBlock(ivec3(x + dx, 4, -7 + dz), gb.surface.oakLeaves);
    }
    std::vector<world::ChunkCoord> dirty;
    w.drainDirty(dirty);
    w.forEachChunk([&](world::ChunkCoord c, const world::ChunkData&) {
        r->upload(c, meshing::meshChunk(w.gatherNeighborhood(c), blocks));
    });

    client::Avatar avatar;
    if (!avatar.load(*r, model, 1.8f, 180.0f))
        return EXIT_FAILURE;

    std::filesystem::create_directories(out);
    const uvec2 size(width, height);
    auto shoot = [&](vec3 eye, vec3 target, const std::string& name) {
        render::View v = render::makeLookAtView(eye, target, {}, size, 128.0f);
        v.drawCrosshair = false;
        for (int i = 0; i < 2; ++i)
            r->render(std::span(&v, 1));
        std::vector<u8> px;
        uvec2 got{0};
        if (!r->readback(px, got) || !render::writePng(out / name, got.x, got.y, px))
            DC_LOG_ERROR("failed to write {}", name);
    };

    // Turnaround: front, three-quarter, side, back, and one mid-stride.
    constexpr f32 kPi = 3.14159265f;
    const f32 yaws[] = {kPi, kPi - 0.6f, kPi / 2.0f, 0.0f, kPi - 0.9f};
    std::vector<render::ModelInstance> instances;
    for (usize i = 0; i < std::size(yaws); ++i) {
        client::AvatarPose p;
        p.feet = vec3(static_cast<f32>(i) * 1.5f - 3.0f, 0.0f, 0.0f);
        p.yaw = yaws[i]; // yaw pi faces the camera at +Z
        p.time = 0.5f;
        if (i == 4) {
            p.horizontalSpeed = 4.3f;
            p.walkPhase = 1.2f;
        }
        instances.push_back(client::poseAvatar(avatar.model(), p, avatar.height(), 0));
    }
    r->setModelInstances(instances);
    shoot(vec3(0.0f, 1.6f, 6.5f), vec3(0.0f, 0.9f, 0.0f), "turnaround.png");
    r->setModelInstances(std::span(instances.data(), 1));
    shoot(vec3(-2.0f, 1.5f, 2.2f), vec3(-3.0f, 1.0f, 0.0f), "closeup.png");

    // Townsfolk lineup: the player, then villager variants 0..9, with chickens
    // pecking about in front.
    client::FigureModels figures;
    std::vector<render::ModelInstance> town;
    if (figures.load(*r, model.parent_path() / "townsfolk") > 0) {
        const creatures::Catalog& cat = creatures::defaultCatalog();
        const creatures::ArchetypeId villager = *cat.find("villager"), chicken = *cat.find("chicken");
        f32 x = -9.6f;
        {
            client::AvatarPose p;
            p.feet = vec3(x, 0.0f, 0.0f);
            p.yaw = kPi;
            town.push_back(client::poseAvatar(avatar.model(), p, avatar.height(), 0));
        }
        for (u8 v = 0; v < 10; ++v) {
            const auto* e = figures.find(villager, v);
            if (!e)
                continue;
            x += v == 1 ? 2.4f : 1.6f; // room for the flower seller's cart
            client::FigurePose p;
            p.feet = vec3(x, 0.0f, 0.0f);
            p.yaw = kPi;
            town.push_back(client::poseFigure(e->model, *e->spec, p, e->height));
        }
        if (const auto* e = figures.find(chicken, 0)) {
            const vec3 spots[] = {{-6.3f, 0.0f, 1.5f}, {-0.9f, 0.0f, 1.8f}, {4.2f, 0.0f, 1.4f}, {8.0f, 0.0f, 1.7f}};
            for (usize i = 0; i < std::size(spots); ++i) {
                client::FigurePose p;
                p.feet = spots[i];
                p.yaw = kPi + 0.9f * static_cast<f32>(i % 2 == 0 ? 1 : -1);
                p.time = 0.2f + 0.25f * static_cast<f32>(i);
                town.push_back(client::poseFigure(e->model, *e->spec, p, e->height));
            }
        }
        r->setModelInstances(town);
        shoot(vec3(-0.8f, 1.7f, 7.6f), vec3(-0.8f, 0.85f, 0.0f), "lineup.png");
        for (usize i = 1; i + 4 < town.size(); i += 5) { // close-ups in groups of five
            r->setModelInstances(town);
            const vec3 c = (town[i].position + town[std::min(i + 4, town.size() - 5)].position) * 0.5f;
            shoot(c + vec3(0.0f, 1.4f, 6.4f), c + vec3(0.0f, 0.95f, 0.0f), std::format("lineup_{}.png", i / 5));
        }
    }

    // Walk cycle: one avatar walking towards the camera's right, 15 fps.
    for (u32 f = 0; f < frames; ++f) {
        const f32 t = static_cast<f32>(f) / 15.0f;
        client::AvatarPose p;
        p.feet = vec3(-3.0f + t * 4.3f * 0.5f, 0.0f, 0.0f);
        p.yaw = -kPi / 2.0f; // facing +X
        p.horizontalSpeed = 4.3f;
        p.walkPhase = t * 4.3f * 7.0f;
        p.time = t;
        const render::ModelInstance inst = client::poseAvatar(avatar.model(), p, avatar.height(), 0);
        r->setModelInstances(std::span(&inst, 1));
        shoot(p.feet + vec3(1.2f, 1.3f, 2.3f), p.feet + vec3(0.0f, 0.75f, 0.0f), std::format("walk_{:03}.png", f));
    }
    DC_LOG_INFO("wrote {} images to {}", 2 + frames, out.string());
    return EXIT_SUCCESS;
}
