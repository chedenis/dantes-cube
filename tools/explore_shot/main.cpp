// dc_explore_shot: the exploration items (workstream P) in the real game,
// rendered offscreen to PNGs for reviews.
//
// The real server (with the game's content) and the real Client run over
// loopback on generated terrain. The player gets a map, a compass, a clock
// and a spyglass, walks a loop holding the map so it fills in, then the
// script takes one picture per item: the map (at two scales), the compass,
// the clock and the raised spyglass. The HUD is drawn exactly as in the game.
//
//   dc_explore_shot [--out DIR] [--size WxH] [--seed N] [--time T]

#include <charconv>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>

#include "blocks.hpp"
#include "combat_hud.hpp"
#include "dc/client/client.hpp"
#include "dc/core/file.hpp"
#include "dc/core/jobs.hpp"
#include "dc/core/log.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "explore_hud.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "render_internal.hpp"

using namespace dc;

namespace {

struct Args {
    std::filesystem::path out = "explore_shots";
    u32 width = 1280, height = 720;
    u64 seed = 7;
    f32 time = 0.15f;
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
        else if (k == "--seed" && parseU64(next(), v))
            a.seed = v;
        else if (k == "--time")
            a.time = std::stof(std::string(next()));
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
    renderer->loadBlockTextures(game::textureLayerNames(blocks, content.get()),
                                fs::executableDir() / "assets" / "textures" / "blocks");
    std::error_code ec;
    std::filesystem::create_directories(args.out, ec);

    JobSystem jobs;
    net::LoopbackNetwork loopback;
    sim::ServerConfig sc;
    sc.sim.content = content;
    sc.sim.spawnCreatures = false;
    sc.sim.seed.value = args.seed;
    sc.sim.viewRadiusChunks = 5;
    sc.sim.startTimeOfDay = args.time;
    sc.sim.dayLengthSeconds = 1200.0f;
    sim::Server server(blocks, sc, loopback.createServer());

    client::ClientConfig cc;
    cc.localPlayerNames = {"Dante"};
    cc.avatarModel = fs::executableDir() / "assets" / "models" / "my_dude.glb";
    client::Client gameClient({&blocks, renderer.get(), &jobs, loopback.connectClient(), content.get()}, cc);
    game::ClientInventoryAccess access(gameClient);
    game::InventoryUi inventoryUi(access, *content, blocks, 1);
    game::CombatHud combat;
    game::ExploreHud explore;
    const game::MapPalette palette(blocks);

    const f32 dt = 1.0f / 60.0f;
    const f32 aspect = static_cast<f32>(args.width) / static_cast<f32>(args.height);
    std::vector<u8> rgba;
    uvec2 size{};
    std::vector<platform::InputSnapshot> inputs(1);
    std::vector<render::UiQuad> ui;
    std::vector<render::View> views;
    auto item = [&](const char* name) { return content->items.find(name).value_or(items::kNoItem); };
    bool given = false;

    // The script: seconds -> what the player does, and when to take a picture.
    struct Shot {
        f64 at;
        const char* name;
    };
    const Shot shots[] = {{14.0, "map"}, {15.0, "map_scale2"}, {17.0, "compass"}, {19.0, "clock"}, {21.5, "spyglass"}};
    usize nextShot = 0;
    bool prevPlace = false;
    for (u64 frame = 0; nextShot < std::size(shots); ++frame) {
        const f64 t = static_cast<f64>(frame) * dt;
        server.update(dt);
        sim::Sim& sim = server.sim();
        const sim::PlayerInfo* me = sim.players().empty() ? nullptr : &sim.players()[0];
        if (me && !given && t > 1.0) {
            given = true;
            for (const char* name : {"map", "compass", "clock", "spyglass"})
                sim.give(me->id, {item(name), 1, 0});
        }
        platform::InputSnapshot in;
        in.connected = true;
        in.device = platform::DeviceKind::KeyboardMouse;
        u32 slot = 0; // hotbar: map, compass, clock, spyglass
        bool place = false;
        if (t < 13.5) { // walk a wide arc with the map out so it fills in
            in.move.y = t > 1.5 ? 1.0f : 0.0f;
            in.look.x = static_cast<f32>(0.25 * dt);
            if (static_cast<u64>(t * 2.0) % 3 == 0)
                in.down.set(static_cast<usize>(platform::Action::Jump));
        } else if (t < 16.0) {
            place = t > 14.5 && t < 14.6; // one click: scale 2
        } else if (t < 18.0) {
            slot = 1;
            in.look.x = static_cast<f32>(0.6 * dt);
        } else if (t < 20.0) {
            slot = 2;
        } else {
            slot = 3;
            in.look.y = t < 20.3 ? static_cast<f32>(-0.4 * dt) : 0.0f;
            place = t > 20.4;
        }
        in.pressed.set(static_cast<usize>(platform::Action::Hotbar1) + slot, gameClient.selectedSlot(0) != slot);
        if (place)
            in.down.set(static_cast<usize>(platform::Action::Place));
        in.pressed.set(static_cast<usize>(platform::Action::Place), place && !prevPlace);
        in.released.set(static_cast<usize>(platform::Action::Place), !place && prevPlace);
        prevPlace = place;
        inputs[0] = in;
        explore.scaleLook(inputs);

        const auto frameViews = gameClient.frame(dt, inputs, aspect);
        views.assign(frameViews.begin(), frameViews.end());
        game::ExplorePlayer p;
        p.tool = game::heldExploreTool(*content, gameClient.inventory(0), gameClient.selectedSlot(0));
        p.view = views.empty() ? nullptr : &views[0];
        p.status = gameClient.status(0);
        p.usePressed = inputs[0].wasPressed(platform::Action::Place);
        p.useDown = inputs[0].isDown(platform::Action::Place);
        explore.update(dt, std::span(&p, 1));
        explore.applyZoom(views);

        ui.clear();
        const bool hidden = false;
        explore.build(uvec2(args.width, args.height), std::span(&p, 1), gameClient.map(), palette, ui);
        combat.build(uvec2(args.width, args.height), dt, std::span(&p.status, 1), std::span(&hidden, 1), ui);
        inventoryUi.build(uvec2(args.width, args.height), dt, ui);
        renderer->setUiQuads(ui);
        renderer->render(views);
        if (t >= shots[nextShot].at) {
            if (!renderer->readback(rgba, size)) {
                DC_LOG_ERROR("readback failed");
                return EXIT_FAILURE;
            }
            const auto path = args.out / std::format("{}.png", shots[nextShot].name);
            if (!render::writePng(path, size.x, size.y, rgba)) {
                DC_LOG_ERROR("could not write {}", path.string());
                return EXIT_FAILURE;
            }
            ++nextShot;
        }
    }
    renderer->waitIdle();
    DC_LOG_INFO("wrote {} shots to {}; map has {} explored column(s)", std::size(shots), args.out.string(),
                gameClient.map().exploredColumns());
    return EXIT_SUCCESS;
}
