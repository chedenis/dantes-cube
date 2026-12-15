// dc_combat_shot: a scripted fight, rendered offscreen to numbered PNGs.
//
// The real server (with the game's content and creatures) and the real
// Client run over loopback on a flat, cave-free world; the script hands the
// player weapons, spawns monsters and plays the input (aim at the nearest
// monster, hold attack in reach, draw and loose the bow at range). The
// combat HUD and the hotbar are drawn exactly as in the game.
//
//   dc_combat_shot [--out DIR] [--frames N] [--every K] [--size WxH] [--third-person]
//                  [--scene melee|bow|mixed|food|boss]
//
// --scene food: a hungry player (food 9, from a players.dcp written into a
// temporary save) builds a campfire, puts raw venison on it and eats bread:
// the food bar, the eating bar and food popping off the fire.
//
// --scene boss puts the Hollow King's lair (dc/sim/boss.hpp) 14 m ahead of the
// player on the flat world: he wakes at once, throws fireballs, and (enraged
// below half health) summons ash imps and slams the ground.

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <limits>
#include <string>
#include <string_view>

#include "blocks.hpp"
#include "combat_hud.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "dc/client/client.hpp"
#include "dc/core/file.hpp"
#include "dc/core/jobs.hpp"
#include "dc/core/log.hpp"
#include "dc/net/transport.hpp"
#include "dc/items/player_save.hpp"
#include "dc/sim/server.hpp"
#include "render_internal.hpp"

using namespace dc;

namespace {

struct Args {
    std::filesystem::path out = "combat_frames";
    u64 frames = 900;
    u64 every = 3;
    u32 width = 960, height = 540;
    bool thirdPerson = false;
    std::string scene = "mixed";
};

bool parseU64(std::string_view s, u64& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        u64 v = 0;
        if (k == "--out")
            a.out = std::string(next());
        else if (k == "--frames" && parseU64(next(), v) && v > 0)
            a.frames = v;
        else if (k == "--every" && parseU64(next(), v) && v > 0)
            a.every = v;
        else if (k == "--third-person")
            a.thirdPerson = true;
        else if (k == "--scene")
            a.scene = std::string(next());
        else if (k == "--size") {
            const std::string_view s = next();
            const usize x = s.find('x');
            u64 w = 0, h = 0;
            if (x == std::string_view::npos || !parseU64(s.substr(0, x), w) || !parseU64(s.substr(x + 1), h))
                return false;
            a.width = static_cast<u32>(w);
            a.height = static_cast<u32>(h);
        } else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
    }
    return true;
}

f32 wrapAngle(f32 a) {
    constexpr f32 kPi = 3.14159265f;
    while (a >= kPi)
        a -= 2.0f * kPi;
    while (a < -kPi)
        a += 2.0f * kPi;
    return a;
}

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parse(argc, argv, args))
        return EXIT_FAILURE;

    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);
    std::shared_ptr<const items::Content> content =
        game::loadGameContent(blocks, (fs::executableDir() / "assets" / "data" / "content.dcc").string());
    if (!content) {
        DC_LOG_ERROR("cannot load content.dcc");
        return EXIT_FAILURE;
    }

    render::OffscreenDesc od;
    od.width = args.width;
    od.height = args.height;
    std::unique_ptr<render::RendererInternal> renderer = render::createOffscreenRenderer(od);
    if (!renderer) {
        DC_LOG_ERROR("no Vulkan 1.3 device: cannot capture");
        return EXIT_FAILURE;
    }
    // Block textures, then the item icons, as the game loads them.
    renderer->loadBlockTextures(game::textureLayerNames(blocks, content.get()),
                                fs::executableDir() / "assets" / "textures" / "blocks");
    std::error_code ec;
    std::filesystem::create_directories(args.out, ec);

    JobSystem jobs;
    net::LoopbackNetwork loopback;
    sim::ServerConfig sc;
    sc.sim.content = content;
    sc.sim.spawnCreatures = false;
    sc.sim.generator.surfaceAmplitude = 0;
    sc.sim.generator.caveDensity = 0.0f;
    sc.sim.viewRadiusChunks = 4;
    const bool bossScene = args.scene == "boss";
    if (bossScene) { // the lair floor 14 m ahead of where players start
        sim::Sim probe(blocks, sc.sim);
        const net::PlayerId q = probe.addPlayer("probe");
        probe.tick({});
        sim::BossLair lair;
        lair.centre = ivec3(glm::floor(probe.player(q)->move.position)) + ivec3(0, -1, -14);
        sc.sim.bossLair = lair;
    }
    const bool foodScene = args.scene == "food";
    if (foodScene) {
        // Start hungry: a save whose player "Dante" has 9 food.
        sc.sim.saveDir = std::filesystem::temp_directory_path() / "dc_food_shot";
        std::filesystem::remove_all(sc.sim.saveDir, ec);
        std::filesystem::create_directories(sc.sim.saveDir, ec);
        items::SavedPlayer sp;
        sp.name = "Dante";
        sp.hasHunger = true;
        sp.hunger.food = 9;
        sp.hunger.saturation = 0.0f;
        fs::writeTextAtomic(sc.sim.saveDir / "players.dcp", items::encodeSavedPlayers(std::span(&sp, 1), content->items));
        sc.sim.campfireCookSeconds = 4.0f; // a quick cook for the capture
    }
    sim::Server server(blocks, sc, loopback.createServer());

    client::ClientConfig cc;
    cc.localPlayerNames = {"Dante"};
    cc.avatarModel = fs::executableDir() / "assets" / "models" / "my_dude.glb";
    cc.figureModels = fs::executableDir() / "assets" / "models" / "townsfolk";
    cc.startInThirdPerson = args.thirdPerson;
    client::Client gameClient({&blocks, renderer.get(), &jobs, loopback.connectClient(), content.get()}, cc);
    game::ClientInventoryAccess access(gameClient);
    game::InventoryUi inventoryUi(access, *content, blocks, 1);
    game::CombatHud hud;

    const f32 dt = 1.0f / 60.0f;
    const f32 aspect = static_cast<f32>(args.width) / static_cast<f32>(args.height);
    std::vector<u8> rgba;
    uvec2 size{};
    u64 written = 0;
    std::vector<platform::InputSnapshot> inputs(1);
    std::vector<render::UiQuad> ui;
    f32 camYaw = 0.0f, camPitch = 0.0f;
    bool armed = false;
    bool prevBreak = false, prevPlace = false;
    auto item = [&](const char* name) { return content->items.find(name).value_or(items::kNoItem); };
    const creatures::Catalog& catalog = server.sim().creatureSystem().catalog();
    const bool melee = args.scene != "bow" && !bossScene;
    const bool bow = args.scene != "melee" && !bossScene;
    const f64 bowFrom = 1.5; // seconds: the bow comes out for anything further than 6 m
    f32 drawHeld = 0.0f;

    for (u64 frame = 0; frame < args.frames; ++frame) {
        const f64 t = static_cast<f64>(frame) * dt;
        server.update(dt);
        sim::Sim& sim = server.sim();
        const sim::PlayerInfo* me = sim.players().empty() ? nullptr : &sim.players()[0];
        platform::InputSnapshot in;
        in.connected = true;
        in.device = platform::DeviceKind::KeyboardMouse;
        bool attack = false, draw = false;
        if (foodScene) {
            if (me && t > 1.0 && !armed) {
                armed = true;
                sim.give(me->id, {item("campfire"), 1, 0});
                sim.give(me->id, {item("raw_venison"), 3, 0});
                sim.give(me->id, {item("bread"), 4, 0});
            }
            // Look down at the ground ahead, place the fire, put meat on it,
            // then look up and eat bread, then watch the fire.
            const f32 wantPitch = t < 4.0 ? -0.75f : t < 8.5 ? 0.25f : -0.6f;
            const f32 rate = 3.0f * dt;
            in.look = vec2(0.0f, std::clamp(wantPitch - camPitch, -rate, rate));
            camPitch += in.look.y;
            const u32 slot = t < 2.4 ? 0u : t < 4.0 ? 1u : 2u;
            in.down.set(static_cast<usize>(platform::Action::Hotbar1) + slot);
            const auto pulse = [&](f64 at) { return t >= at && t < at + 0.1; };
            draw = pulse(2.0) || pulse(2.8) || pulse(3.2) || pulse(3.6) || (t > 4.4 && t < 8.2);
            if (in.down[static_cast<usize>(platform::Action::Hotbar1) + slot]) {
                in.pressed.set(static_cast<usize>(platform::Action::Hotbar1) + slot);
                in.down.reset(static_cast<usize>(platform::Action::Hotbar1) + slot);
            }
            if (draw)
                in.down.set(static_cast<usize>(platform::Action::Place));
            in.pressed.set(static_cast<usize>(platform::Action::Place), draw && !prevPlace);
            in.released.set(static_cast<usize>(platform::Action::Place), !draw && prevPlace);
            prevPlace = draw;
            inputs[0] = in;
            const auto views = gameClient.frame(dt, inputs, aspect);
            ui.clear();
            const client::PlayerStatus st = gameClient.status(0);
            const bool hidden = false;
            hud.build(uvec2(args.width, args.height), dt, std::span(&st, 1), std::span(&hidden, 1), ui);
            inventoryUi.build(uvec2(args.width, args.height), dt, ui);
            renderer->setUiQuads(ui);
            renderer->render(views);
            if ((frame + 1) % args.every == 0) {
                if (!renderer->readback(rgba, size))
                    return EXIT_FAILURE;
                if (!render::writePng(args.out / std::format("frame_{:05}.png", written++), size.x, size.y, rgba))
                    return EXIT_FAILURE;
            }
            continue;
        }
        if (me && t > 1.0 && !armed) {
            armed = true;
            sim.give(me->id, {item(bossScene ? "hellfire_sword" : "iron_sword"), 1, 0});
            sim.give(me->id, {item("hunting_bow"), 1, 0});
            sim.give(me->id, {item("iron_war_axe"), 1, 0});
            sim.give(me->id, {item("arrow"), 32, 0});
            sim.give(me->id, {item("cobblestone"), 16, 0});
            const vec3 at = me->move.position;
            if (melee) {
                sim.creatureSystem().spawn(*catalog.find("gloomling"), at + vec3(-1.5f, 0.0f, -7.0f));
                sim.creatureSystem().spawn(*catalog.find("gloomling"), at + vec3(1.5f, 0.0f, -8.0f));
                sim.creatureSystem().spawn(*catalog.find("gloomling"), at + vec3(0.0f, 0.0f, -9.0f), 1);
            }
            if (bow) {
                sim.creatureSystem().spawn(*catalog.find("bone_knight"), at + vec3(2.0f, 0.0f, -22.0f));
                sim.creatureSystem().spawn(*catalog.find("bone_knight"), at + vec3(-3.0f, 0.0f, -26.0f), 1);
            }
        }
        if (me && armed) {
            // Nearest live monster.
            vec3 best{0.0f};
            f32 bestDist = std::numeric_limits<f32>::max();
            std::vector<creatures::Target> targets;
            sim.creatureSystem().query(me->move.position, 64.0f, targets);
            for (const creatures::Target& tg : targets) {
                const vec3 c = (tg.min + tg.max) * 0.5f;
                const f32 d = glm::distance(c, me->move.position);
                if (d < bestDist) {
                    bestDist = d;
                    best = c;
                }
            }
            const bool useBow = bow && t >= bowFrom && bestDist > 6.0f;
            in.down.set(static_cast<usize>(platform::Action::Hotbar1) + (useBow ? 1 : 0)); // slot 1 sword, 2 bow
            if (bestDist < 1000.0f) {
                const vec3 eye = me->move.position + vec3(0.0f, 1.62f, 0.0f);
                vec3 d = best - eye;
                if (useBow) { // aim high enough for the drop of a full-draw arrow
                    const f32 flight = glm::length(d) / 42.0f;
                    d.y += 0.5f * sc.sim.arrowGravity * flight * flight;
                }
                const f32 wantYaw = std::atan2(-d.x, -d.z);
                const f32 wantPitch = std::atan2(d.y, glm::length(vec2(d.x, d.z)));
                const f32 dy = wrapAngle(wantYaw - camYaw), dp = wantPitch - camPitch;
                const f32 rate = 6.0f * dt;
                in.look = vec2(std::clamp(dy, -rate, rate), std::clamp(dp, -rate, rate));
                camYaw = wrapAngle(camYaw + in.look.x);
                camPitch += in.look.y;
                const bool aimed = std::abs(dy) < 0.12f;
                if (useBow) {
                    if (aimed && drawHeld < 1.0f) {
                        draw = true;
                        drawHeld += dt;
                    } else {
                        drawHeld = 0.0f; // loose
                    }
                } else {
                    attack = aimed && bestDist < (bossScene ? 3.8f : 2.6f);
                    // Step in when the pack is a little too far, back off when crowded.
                    in.move.y = bestDist > 8.0f ? 0.0f : bestDist > 2.2f ? 0.6f : bestDist < 1.2f ? -0.4f : 0.0f;
                }
            }
        }
        if (attack)
            in.down.set(static_cast<usize>(platform::Action::Break));
        if (draw)
            in.down.set(static_cast<usize>(platform::Action::Place));
        in.pressed.set(static_cast<usize>(platform::Action::Break), attack && !prevBreak);
        in.pressed.set(static_cast<usize>(platform::Action::Place), draw && !prevPlace);
        in.released.set(static_cast<usize>(platform::Action::Place), !draw && prevPlace);
        for (u32 s = 0; s < 2; ++s) // hotbar keys are edge-triggered
            if (in.down[static_cast<usize>(platform::Action::Hotbar1) + s]) {
                in.pressed.set(static_cast<usize>(platform::Action::Hotbar1) + s);
                in.down.reset(static_cast<usize>(platform::Action::Hotbar1) + s);
            }
        prevBreak = attack;
        prevPlace = draw;
        inputs[0] = in;

        const auto views = gameClient.frame(dt, inputs, aspect);
        ui.clear();
        const client::PlayerStatus st = gameClient.status(0);
        const bool hidden = false;
        hud.build(uvec2(args.width, args.height), dt, std::span(&st, 1), std::span(&hidden, 1), ui);
        inventoryUi.build(uvec2(args.width, args.height), dt, ui);
        renderer->setUiQuads(ui);
        renderer->render(views);
        if ((frame + 1) % args.every == 0) {
            if (!renderer->readback(rgba, size)) {
                DC_LOG_ERROR("readback failed");
                return EXIT_FAILURE;
            }
            const auto path = args.out / std::format("frame_{:05}.png", written++);
            if (!render::writePng(path, size.x, size.y, rgba)) {
                DC_LOG_ERROR("could not write {}", path.string());
                return EXIT_FAILURE;
            }
        }
    }
    renderer->waitIdle();
    const sim::PlayerInfo* me = server.sim().players().empty() ? nullptr : &server.sim().players()[0];
    DC_LOG_INFO("captured {} frames to {}; kills {}, health {}/{}", written, args.out.string(), me ? me->kills : 0,
                me ? me->health : 0, me ? me->maxHealth : 0);
    return EXIT_SUCCESS;
}
