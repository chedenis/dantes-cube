// dc_demo_capture: runs the Milestone 1 game (in-process server over loopback,
// the real Client, the autopilot script) with a fixed 1/60 s step and the
// Vulkan renderer drawing offscreen, and writes numbered PNG frames. The
// result is the same every run, so recordings for reviews and PRs need no
// window, display or person.
//
//   dc_demo_capture [--players N] [--frames N] [--every K] [--size WxH]
//                   [--out DIR] [--world DIR] [--seed N] [--heading RADIANS]
//     --third-person  camera behind the avatar
//     --towns     generate trees and towns (with villagers), as the game does
//     --every K   write every K-th frame (default 6, i.e. 10 images per game second)
//     --world DIR save folder; deleted first so the run starts from a new world
//     --hud       draw the coordinate HUD (position, facing, what is underfoot)
//     --agent F   player 1 plays the agent script F (game/agent) instead of the
//                 autopilot, in the full game world (trees, towns); the capture
//                 ends a second after the script finishes (or at --frames)
//     --give ITEM survival rules (inventories, tool tiers, hold-to-break) and
//                 every player starts holding ITEM (repeatable: hotbar order)
//     --wear ITEM like --give, then every player puts the armour piece on
//     --time T    start at time of day T (0 sunrise, 0.25 noon, 0.5 sunset, 0.75 midnight)
//     --day-length S  seconds per day (0 = no cycle); short days show dusk turning to night

#include <charconv>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include "agent_input.hpp"
#include "autopilot.hpp"
#include "blocks.hpp"
#include "item_content.hpp"
#include "nature_features.hpp"
#include "settlements.hpp"
#include "dc/client/client.hpp"
#include "dc/core/file.hpp"
#include "dc/core/jobs.hpp"
#include "dc/core/log.hpp"
#include "dc/items/inventory.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "nature_features.hpp"
#include "settlements.hpp"
#include "render_internal.hpp"

using namespace dc;

namespace {

struct Args {
    u32 players = 1;
    u64 frames = 960;
    u64 every = 6;
    u32 width = 1280, height = 720;
    std::filesystem::path out = "demo_frames";
    std::filesystem::path world = "demo_world";
    bool seedSet = false;
    u64 seed = 0;
    f32 heading = 1.57f;
    bool thirdPerson = false;
    bool hud = false;
    std::string agent;
    bool towns = false;
    std::vector<std::string> give;
    std::vector<std::string> wear;
    f32 timeOfDay = -1.0f; // --time
    f32 dayLengthSeconds = -1.0f; // --day-length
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
        if (k == "--players" && parseU64(next(), v) && v >= 1 && v <= platform::kMaxLocalPlayers)
            a.players = static_cast<u32>(v);
        else if (k == "--frames" && parseU64(next(), v) && v > 0)
            a.frames = v;
        else if (k == "--every" && parseU64(next(), v) && v > 0)
            a.every = v;
        else if (k == "--out")
            a.out = std::string(next());
        else if (k == "--world")
            a.world = std::string(next());
        else if (k == "--seed" && parseU64(next(), v)) {
            a.seed = v;
            a.seedSet = true;
        } else if (k == "--hud") {
            a.hud = true;
        } else if (k == "--agent") {
            a.agent = std::string(next());
        } else if (k == "--third-person") {
            a.thirdPerson = true;
        } else if (k == "--towns") {
            a.towns = true;
        } else if (k == "--give") {
            a.give.emplace_back(next());
        } else if (k == "--wear") {
            a.wear.emplace_back(next());
        } else if (k == "--time") {
            a.timeOfDay = std::stof(std::string(next()));
        } else if (k == "--day-length") {
            a.dayLengthSeconds = std::stof(std::string(next()));
        } else if (k == "--heading") {
            a.heading = std::stof(std::string(next()));
        } else if (k == "--size") {
            const std::string_view sz = next();
            const std::size_t x = sz.find('x');
            u64 w = 0, h = 0;
            if (x == std::string_view::npos || !parseU64(sz.substr(0, x), w) || !parseU64(sz.substr(x + 1), h) ||
                w < 64 || h < 64 || w > 8192 || h > 8192)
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

    render::OffscreenDesc od;
    od.width = args.width;
    od.height = args.height;
    std::unique_ptr<render::RendererInternal> renderer = render::createOffscreenRenderer(od);
    if (!renderer) {
        DC_LOG_ERROR("no Vulkan 1.3 device: cannot capture");
        return EXIT_FAILURE;
    }
    renderer->loadBlockTextures(blocks.textureNames(), fs::executableDir() / "assets" / "textures" / "blocks");

    std::error_code ec;
    std::filesystem::remove_all(args.world, ec);
    std::filesystem::create_directories(args.out, ec);

    JobSystem jobs;
    net::LoopbackNetwork loopback;
    sim::ServerConfig sc;
    sc.sim.saveDir = args.world;
    if (args.seedSet)
        sc.sim.seed.value = args.seed;
    if (args.towns || !args.agent.empty()) { // as game/client/main.cpp: nature first, towns after
        sc.sim.featurePasses.push_back(game::makeNatureFeatures(blocks));
        auto towns = std::make_shared<game::TownPass>(blocks);
        sc.sim.featurePasses.push_back(towns);
        sc.sim.generatedSigns = game::townSignSource(towns);
        sc.sim.settlements = game::makeTownSettlements(towns, blocks, sc.sim.seed, sc.sim.generator);
    }
    std::shared_ptr<const items::Content> content;
    if (!args.give.empty() || !args.wear.empty()) {
        content = game::loadGameContent(blocks);
        if (!content)
            return EXIT_FAILURE;
        sc.sim.content = content;
    }
    if (args.dayLengthSeconds >= 0.0f)
        sc.sim.dayLengthSeconds = args.dayLengthSeconds;
    sim::Server server(blocks, sc, loopback.createServer());
    if (args.timeOfDay >= 0.0f)
        server.sim().setTimeOfDay(args.timeOfDay);

    client::ClientConfig cc;
    cc.localPlayerNames.clear();
    for (u32 i = 0; i < args.players; ++i)
        cc.localPlayerNames.push_back(std::format("Player {}", i + 1));
    cc.avatarModel = fs::executableDir() / "assets" / "models" / "my_dude.glb";
    cc.figureModels = fs::executableDir() / "assets" / "models" / "townsfolk";
    cc.startInThirdPerson = args.thirdPerson;
    client::Client gameClient({&blocks, renderer.get(), &jobs, loopback.connectClient(), content.get()}, cc);

    game::Autopilot autopilot(args.heading);
    std::unique_ptr<game::AgentInput> agent;
    if (!args.agent.empty())
        agent = std::make_unique<game::AgentInput>(blocks, args.agent, "-");
    auto playerOf = [&](u32 i) -> const sim::PlayerInfo* {
        for (const sim::PlayerInfo& p : server.sim().players())
            if (p.name == cc.localPlayerNames[i])
                return &p;
        return nullptr;
    };
    std::vector<render::View> hudViews;
    u64 idleFrames = 0;
    std::vector<platform::InputSnapshot> inputs(args.players);
    const f32 dt = 1.0f / 60.0f;
    const f32 aspect = static_cast<f32>(args.width) / static_cast<f32>(args.height);
    std::vector<u8> rgba;
    uvec2 size{};
    u64 written = 0;
    std::vector<bool> given(args.players, false);
    for (u64 frame = 0; frame < args.frames; ++frame) {
        const f64 t = static_cast<f64>(frame) * dt;
        server.update(dt);
        for (u32 i = 0; i < args.players && content; ++i)
            if (const sim::PlayerInfo* p = playerOf(i); p && !given[i]) {
                given[i] = true;
                for (const std::string& name : args.give)
                    if (auto item = content->items.find(name))
                        server.sim().give(p->id, {*item, 1, 0});
                    else
                        DC_LOG_WARN("--give: no item '{}'", name);
                for (const std::string& name : args.wear) {
                    const auto item = content->items.find(name);
                    if (!item || !content->items.info(*item).isArmor()) {
                        DC_LOG_WARN("--wear: no armour '{}'", name);
                        continue;
                    }
                    server.sim().give(p->id, {*item, 1, 0});
                    for (u32 s = 0; s < items::kInventorySlots; ++s)
                        if (p->inventory.slot(s).item == *item) {
                            gameClient.requestMoveSlot(i, static_cast<u8>(s),
                                                       static_cast<u8>(items::armorSlot(content->items.info(*item).armor.slot)));
                            break;
                        }
                }
            }
        for (u32 i = 0; i < args.players; ++i)
            inputs[i] = agent && i == 0 ? agent->input(&server.sim(), playerOf(0), dt) : autopilot.input(i, t, dt);
        const auto views = gameClient.frame(dt, inputs, aspect);
        hudViews.assign(views.begin(), views.end());
        if (args.hud)
            for (u32 i = 0; i < hudViews.size(); ++i)
                hudViews[i].hudText = game::hudFor(hudViews[i], &server.sim(), playerOf(i), blocks,
                                                   agent && i == 0 ? &agent->agent() : nullptr, false);
        renderer->render(hudViews);
        if (agent && agent->agent().idle() && agent->agent().time() > 1.0 && ++idleFrames > 60)
            break;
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
    const render::RenderStats rs = renderer->stats();
    DC_LOG_INFO("captured {} frames to {} ({} chunks resident, {} drawn, {} quads)", written, args.out.string(),
                rs.chunksResident, rs.chunksDrawn, rs.quadsDrawn);
    server.sim().save();
    return EXIT_SUCCESS;
}
