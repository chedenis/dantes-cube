// avatar_gallery: draws the player avatar (game/assets/models) on a small
// grass stage with the real Vulkan renderer (offscreen) and writes PNGs: a
// turnaround (front, side, back, walking) and, with --frames, a walk cycle.
// For reviewing a new avatar model without running the game. With the
// townsfolk models (game/assets/models/townsfolk) next to it, also a lineup of
// the player and every townsfolk with chickens, and with --frames a walk cycle
// of the whole town. Also armour.png / armour_back.png: bare, then full
// leather, iron, garnet and hellfire sets.
//
//   avatar_gallery [--model FILE.glb] [--out DIR] [--size WxH] [--frames N]

#include <charconv>
#include <span>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>

#include "armor_view.hpp"
#include "avatar.hpp"
#include "item_content.hpp"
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

    // Armour: bare, then a full set of each material, front and back.
    if (const auto content =
            game::loadGameContent(blocks, (fs::executableDir() / "assets" / "data" / "content.dcc").string())) {
        const char* sets[][4] = {{"", "", "", ""},
                                 {"leather_cap", "leather_tunic", "leather_trousers", "leather_boots"},
                                 {"iron_helmet", "iron_chestplate", "iron_leggings", "iron_boots"},
                                 {"garnet_helmet", "garnet_chestplate", "garnet_leggings", "garnet_boots"},
                                 {"hellfire_helmet", "hellfire_chestplate", "hellfire_leggings", "hellfire_boots"}};
        for (const f32 baseYaw : {kPi, 0.6f}) {
            std::vector<render::ModelInstance> dudes;
            std::vector<render::WorldQuad> quads;
            for (usize i = 0; i < std::size(sets); ++i) {
                client::AvatarPose p;
                p.feet = vec3(static_cast<f32>(i) * 1.5f - 3.0f, 0.0f, 0.0f);
                p.yaw = baseYaw - (i == 4 ? 0.5f : 0.0f);
                p.time = 0.5f;
                dudes.push_back(client::poseAvatar(avatar.model(), p, avatar.height(), 0));
                std::array<u16, 4> worn{};
                for (usize k = 0; k < 4; ++k)
                    if (auto id = content->items.find(sets[i][k]))
                        worn[k] = *id;
                client::appendWornArmor(quads, *content, worn, dudes.back(), avatar.height(), ~0u);
            }
            r->setModelInstances(dudes);
            r->setWorldQuads(quads);
            shoot(vec3(0.0f, 1.6f, baseYaw > 1.0f ? 6.5f : -6.5f), vec3(0.0f, 0.9f, 0.0f),
                  baseYaw > 1.0f ? "armour.png" : "armour_back.png");
            if (baseYaw > 1.0f)
                shoot(vec3(0.0f, 1.3f, 3.0f), vec3(0.0f, 0.75f, 0.0f), "armour_closeup.png");
        }
        r->setWorldQuads({});
    }

    // Townsfolk: a two-row lineup of the player and every villager variant
    // (as modelled), a close-up of the five newest, and a crowd showing the
    // per-villager skin and hair colours.
    client::FigureModels figures;
    if (figures.load(*r, model.parent_path() / "townsfolk") > 0) {
        const creatures::Catalog& cat = creatures::defaultCatalog();
        const creatures::ArchetypeId villager = *cat.find("villager"), chicken = *cat.find("chicken");
        const u8 looks = static_cast<u8>(cat.get(villager).model.palettes.size());
        std::vector<render::ModelInstance> town;
        auto person = [&](u8 variant, vec3 feet, u32 recolor) {
            if (const auto* e = figures.find(villager, variant)) {
                client::FigurePose p;
                p.feet = feet;
                p.yaw = kPi;
                p.recolor = recolor;
                town.push_back(client::poseFigure(e->model, *e->spec, p, e->height));
            }
        };
        auto hens = [&](std::span<const vec3> spots) {
            if (const auto* e = figures.find(chicken, 0))
                for (usize i = 0; i < spots.size(); ++i) {
                    client::FigurePose p;
                    p.feet = spots[i];
                    p.yaw = kPi + 0.9f * static_cast<f32>(i % 2 == 0 ? 1 : -1);
                    p.time = 0.2f + 0.25f * static_cast<f32>(i);
                    town.push_back(client::poseFigure(e->model, *e->spec, p, e->height));
                }
        };
        {
            client::AvatarPose p;
            p.feet = vec3(-6.4f, 0.0f, 1.2f);
            p.yaw = kPi;
            town.push_back(client::poseAvatar(avatar.model(), p, avatar.height(), 0));
        }
        const u8 front = static_cast<u8>((looks + 1) / 2);
        for (u8 v = 0; v < looks; ++v) {
            const bool back = v >= front;
            const f32 slot = static_cast<f32>(back ? v - front : v + 1);
            f32 x = -6.4f + slot * 1.6f + (back ? 0.8f : 0.0f);
            if (!back && v >= 1)
                x += 0.8f; // room for the flower seller's cart
            person(v, vec3(x, 0.0f, back ? -2.6f : 1.2f), 0);
        }
        const vec3 lineupHens[] = {{-4.6f, 0.0f, 2.8f}, {0.3f, 0.0f, 3.1f}, {4.4f, 0.0f, 2.7f}};
        hens(lineupHens);
        r->setModelInstances(town);
        shoot(vec3(-0.2f, 5.2f, 8.8f), vec3(-0.2f, 0.4f, -0.8f), "lineup.png");

        town.clear();
        for (u8 v = 10; v < looks; ++v)
            person(v, vec3(-3.2f + static_cast<f32>(v - 10) * 1.6f, 0.0f, 0.0f), 0);
        r->setModelInstances(town);
        shoot(vec3(0.0f, 1.5f, 6.0f), vec3(0.0f, 0.9f, 0.0f), "new_townsfolk.png");

        // A crowd: the same few townsfolk as different people.
        town.clear();
        const u8 crowd[] = {8, 11, 6, 2, 12, 13, 3, 14};
        for (usize i = 0; i < 16; ++i) {
            const u8 v = crowd[i % std::size(crowd)];
            const auto* e = figures.find(villager, v);
            if (!e)
                continue;
            const bool back = i >= 8;
            const f32 x = -5.6f + static_cast<f32>(i % 8) * 1.6f + (back ? 0.8f : 0.0f);
            person(v, vec3(x, 0.0f, back ? -2.6f : 1.2f), client::figureRecolor(*e->spec, 1000 + i * 7));
        }
        const vec3 crowdHens[] = {{-3.0f, 0.0f, 2.8f}, {2.6f, 0.0f, 3.0f}};
        hens(crowdHens);
        r->setModelInstances(town);
        shoot(vec3(0.0f, 5.2f, 8.6f), vec3(0.0f, 0.4f, -0.8f), "variations.png");

        // Deer (fawn archetype): facing the camera, three-quarter and side on,
        // plus a close-up of the face.
        if (const auto* e = figures.find(*cat.find("fawn"), 0)) {
            town.clear();
            const f32 deerYaws[] = {kPi, kPi - 0.7f, kPi / 2.0f};
            for (usize i = 0; i < std::size(deerYaws); ++i) {
                client::FigurePose p;
                p.feet = vec3(-1.8f + static_cast<f32>(i) * 1.8f, 0.0f, 0.0f);
                p.yaw = deerYaws[i];
                town.push_back(client::poseFigure(e->model, *e->spec, p, e->height));
            }
            r->setModelInstances(town);
            shoot(vec3(0.0f, 1.4f, 4.2f), vec3(0.0f, 0.6f, 0.0f), "deer.png");
            shoot(vec3(-1.8f, 0.95f, 1.5f), vec3(-1.8f, 0.85f, 0.0f), "deer_face.png");
        }
        // Rabbits beside a deer for scale, and a rabbit close-up.
        if (const auto* rb = figures.find(*cat.find("rabbit"), 0)) {
            town.clear();
            const f32 bunnyYaws[] = {kPi, kPi - 0.7f, kPi / 2.0f};
            for (usize i = 0; i < std::size(bunnyYaws); ++i) {
                client::FigurePose p;
                p.feet = vec3(-0.3f + static_cast<f32>(i) * 0.6f, 0.0f, 0.6f);
                p.yaw = bunnyYaws[i];
                town.push_back(client::poseFigure(rb->model, *rb->spec, p, rb->height));
            }
            if (const auto* e = figures.find(*cat.find("fawn"), 0)) {
                client::FigurePose p;
                p.feet = vec3(-1.6f, 0.0f, -0.2f);
                p.yaw = kPi - 0.5f;
                town.push_back(client::poseFigure(e->model, *e->spec, p, e->height));
            }
            r->setModelInstances(town);
            shoot(vec3(0.0f, 1.0f, 3.4f), vec3(-0.4f, 0.4f, 0.0f), "rabbits.png");
            shoot(vec3(-0.3f, 0.32f, 1.25f), vec3(-0.3f, 0.22f, 0.6f), "rabbit_face.png");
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
