// Dante's Cube client. Always runs a server: in-process over loopback for
// single player and split screen, or a remote one over the network (WS8).
//
//   dantes_cube [--players N] [--frames N] [--connect host:port | --host [port]]
//               [--world DIR] [--seed N] [--no-save] [--size WxH]
//               [--autopilot] [--fixed-dt] [--overlay] [--stress-jobs] [--creative]
//               [--avatar FILE.glb] [--third-person]
//               [--agent SCRIPT|-] [--agent-log FILE|-] [--no-hud]
//     --players N    local split-screen players (1-4)
//     --connect A    join a dedicated or player-hosted server at host:port
//     --host [port]  host an online game others can --connect to (default port 27020)
//     --world DIR    save folder (default: saves/world); an existing world loads from it
//     --seed N       seed for a new world (an existing world keeps its own)
//     --no-save      play without reading or writing a save
//     --size WxH     window size (default 1600x900)
//     --autopilot    scripted input (demo recordings); see autopilot.cpp
//     --fixed-dt     advance 1/60 s per frame whatever the wall clock says
//     --overlay      show the ImGui debug overlay from the first frame
//     --stress-jobs  run a parallel dummy workload every frame (profiler demo)
//     --creative     no inventory: place any block from a palette (implied by --autopilot)
//     --avatar F     player model (default assets/models/my_dude.glb next to the exe)
//     --third-person start with the camera behind your avatar (F5 toggles)
//     --agent S      player 1 is driven by the agent (game/agent/agent.hpp): commands
//                    from file S, or typed on stdin with "-" (goto X Y Z, dig, map, ...)
//     --agent-log F  agent events and a state line per second as JSON lines ("-" = stdout)
//     --no-hud       hide the coordinate HUD (F3 cycles: compact, detailed, off)
//
// Controls: mouse look, WASD move, Space jump, Ctrl crouch, Shift sprint,
// left click break, right click place, wheel picks the hotbar slot, F5 third person, Esc frees the mouse.
// The HUD in the top-left corner shows where you are: position (X east, Y up,
// Z south), block and chunk, compass facing, the block underfoot; F3 cycles it.
// Broken blocks go into your inventory; E opens crafting (wheel picks a recipe,
// right click crafts, E or left click closes). See docs/crafting.md.

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cmath>
#include <vector>
#include <format>
#include <cstdlib>
#include <string_view>

#include "agent_input.hpp"
#include "autopilot.hpp"
#include "blocks.hpp"
#include "combat_hud.hpp"
#include "inventory_ui.hpp"
#include "item_content.hpp"
#include "nature_features.hpp"
#include "settlements.hpp"
#include "town_ground.hpp"
#include "dc/client/client.hpp"
#include "dc/core/file.hpp"
#include "dc/core/jobs.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/core/time.hpp"
#include "dc/net/transport.hpp"
#include "dc/platform/window.hpp"
#include "dc/render/renderer.hpp"
#include "dc/sim/server.hpp"
#include "dc/tools/debug_ui.hpp"

#if DC_WITH_IMGUI
#include <imgui.h>
#endif

namespace {

struct Args {
    dc::u32 players = 1;
    dc::u64 frames = 0; // 0 = until the window closes
    std::string connect;
    bool host = false;
    dc::u16 hostPort = dc::net::kDefaultPort;
    std::string worldDir = "saves/world";
    bool save = true;
    bool seedSet = false;
    dc::u64 seed = 0;
    dc::u32 width = 1600;
    dc::u32 height = 900;
    bool autopilot = false;
    bool fixedDt = false;
    bool overlay = false;
    bool stressJobs = false;
    bool creative = false;
    bool thirdPerson = false;
    std::filesystem::path avatar;
    std::string agentScript;
    std::string agentLog;
    bool hud = true;
};

bool parseU64(std::string_view s, dc::u64& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

bool parseArgs(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        dc::u64 v = 0;
        if (k == "--players" && parseU64(next(), v) && v >= 1 && v <= dc::platform::kMaxLocalPlayers)
            a.players = static_cast<dc::u32>(v);
        else if (k == "--frames" && parseU64(next(), v))
            a.frames = v;
        else if (k == "--connect")
            a.connect = std::string(next());
        else if (k == "--host") {
            a.host = true;
            if (i + 1 < argc && parseU64(argv[i + 1], v) && v > 0 && v <= 65535) {
                a.hostPort = static_cast<dc::u16>(v);
                ++i;
            }
        } else if (k == "--world")
            a.worldDir = std::string(next());
        else if (k == "--seed" && parseU64(next(), v)) {
            a.seed = v;
            a.seedSet = true;
        } else if (k == "--no-save")
            a.save = false;
        else if (k == "--size") {
            const std::string_view sz = next();
            const std::size_t x = sz.find('x');
            dc::u64 w = 0, h = 0;
            if (x == std::string_view::npos || !parseU64(sz.substr(0, x), w) || !parseU64(sz.substr(x + 1), h) ||
                w < 64 || h < 64 || w > 16384 || h > 16384) {
                DC_LOG_ERROR("--size wants WIDTHxHEIGHT, e.g. 1280x720");
                return false;
            }
            a.width = static_cast<dc::u32>(w);
            a.height = static_cast<dc::u32>(h);
        } else if (k == "--autopilot")
            a.autopilot = true;
        else if (k == "--fixed-dt")
            a.fixedDt = true;
        else if (k == "--overlay")
            a.overlay = true;
        else if (k == "--stress-jobs")
            a.stressJobs = true;
        else if (k == "--creative")
            a.creative = true;
        else if (k == "--third-person")
            a.thirdPerson = true;
        else if (k == "--avatar" && i + 1 < argc)
            a.avatar = argv[++i];
        else if (k == "--agent" && i + 1 < argc)
            a.agentScript = argv[++i];
        else if (k == "--agent-log" && i + 1 < argc)
            a.agentLog = argv[++i];
        else if (k == "--no-hud")
            a.hud = false;
        else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
    }
    if (!a.agentScript.empty() && !a.connect.empty()) {
        DC_LOG_ERROR("--agent needs the in-process server (not --connect)");
        return false;
    }
    if (a.host && !a.connect.empty()) {
        DC_LOG_ERROR("--host and --connect cannot be used together");
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    using namespace dc;
    Args args;
    if (!parseArgs(argc, argv, args))
        return EXIT_FAILURE;

    DC_LOG_INFO("Dante's Cube client starting ({} local player(s))", args.players);

    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);

    platform::WindowDesc wd;
    wd.width = args.width;
    wd.height = args.height;
    auto window = platform::Window::create(wd);
    if (!window) {
        DC_LOG_ERROR("could not create a window");
        return EXIT_FAILURE;
    }
    auto renderer = render::Renderer::create(*window);

    // Items and recipes; without them (or with --creative) blocks are free.
    std::shared_ptr<const items::Content> content;
    if (!args.creative && !args.autopilot) {
        content = game::loadGameContent(blocks);
        if (!content)
            DC_LOG_WARN("no item content; playing in creative mode");
    }
    // Block textures, then the item icons (game::textureLayerNames).
    renderer->loadBlockTextures(game::textureLayerNames(blocks, content.get()),
                                fs::executableDir() / "assets" / "textures" / "blocks");

    JobSystem jobs;
    DC_LOG_INFO("job system: {} threads", jobs.threadCount());

    const tools::PanelId jobsPanel = tools::registerPanel("Jobs", [&] {
#if DC_WITH_IMGUI
        ImGui::Text("Threads: %u (main + %u workers)", jobs.threadCount(), jobs.threadCount() - 1);
        ImGui::Checkbox("Stress workload", &args.stressJobs);
#endif
    });
    tools::setOverlayVisible(args.overlay);
    std::vector<f32> stressData(args.stressJobs ? 1u << 16 : 0u);

    // Local server over loopback unless connecting to a remote one. A hosted
    // game runs the same server on GameNetworkingSockets and joins it over localhost.
    net::LoopbackNetwork loopback;
    std::unique_ptr<sim::Server> localServer;
    std::unique_ptr<net::Transport> clientTransport;
    if (args.connect.empty()) {
        sim::ServerConfig sc;
        sc.sim.content = content;
        if (args.seedSet)
            sc.sim.seed.value = args.seed;
        { // nature first (keeping off town ground), then towns; their villagers live there
            auto towns = std::make_shared<game::TownPass>(blocks);
            sc.sim.featurePasses.push_back(game::makeNatureFeatures(blocks, game::townReservedGround(towns)));
            sc.sim.featurePasses.push_back(towns);
            sc.sim.settlements = game::makeTownSettlements(towns, blocks, sc.sim.seed, sc.sim.generator);
        }
        if (args.save)
            sc.sim.saveDir = args.worldDir;
        if (args.host) {
            auto serverTransport = net::createGnsServer(args.hostPort);
            if (!serverTransport) {
                DC_LOG_ERROR("could not host on port {} (is this build without GameNetworkingSockets?)",
                             args.hostPort);
                return EXIT_FAILURE;
            }
            localServer = std::make_unique<sim::Server>(blocks, sc, std::move(serverTransport));
            clientTransport = net::createGnsClient(std::format("127.0.0.1:{}", args.hostPort));
            DC_LOG_INFO("hosting on port {}", args.hostPort);
        } else {
            localServer = std::make_unique<sim::Server>(blocks, sc, loopback.createServer());
            clientTransport = loopback.connectClient();
        }
        if (!clientTransport) {
            DC_LOG_ERROR("could not join the local server");
            return EXIT_FAILURE;
        }
    } else {
        clientTransport = net::createGnsClient(args.connect);
        if (!clientTransport) {
            DC_LOG_ERROR("could not connect to {}", args.connect);
            return EXIT_FAILURE;
        }
    }

    client::ClientConfig cc;
    cc.localPlayerNames.clear();
    for (u32 i = 0; i < args.players; ++i)
        cc.localPlayerNames.push_back(std::format("Player {}", i + 1));
    cc.avatarModel = args.avatar.empty() ? fs::executableDir() / "assets" / "models" / "my_dude.glb" : args.avatar;
    cc.figureModels = fs::executableDir() / "assets" / "models" / "townsfolk";
    cc.startInThirdPerson = args.thirdPerson;
    client::Client gameClient({&blocks, renderer.get(), &jobs, std::move(clientTransport), content.get()}, cc);
    game::ClientInventoryAccess inventoryAccess(gameClient);
    std::unique_ptr<game::InventoryUi> inventoryUi;
    if (content)
        inventoryUi = std::make_unique<game::InventoryUi>(inventoryAccess, *content, blocks, args.players);
    std::vector<render::UiQuad> uiQuads;
    game::CombatHud combatHud;
    std::vector<client::PlayerStatus> statuses;
    std::unique_ptr<bool[]> hiddenFlags = std::make_unique<bool[]>(args.players);

    // A headless build (null window) has no way to close, so cap it.
    if (window->isHeadless() && args.frames == 0)
        args.frames = 60;

    // Mouse look needs the mouse captured; Esc frees it, a click takes it back.
    const bool useAgent = !args.agentScript.empty();
    const bool interactive = !window->isHeadless() && !args.autopilot && !useAgent;
    if (interactive)
        window->setMouseCaptured(true);
    bool inventoryWasOpen = false;

    game::Autopilot autopilot;
    std::unique_ptr<game::AgentInput> agentInput;
    if (useAgent)
        agentInput = std::make_unique<game::AgentInput>(blocks, args.agentScript, args.agentLog);
    // The authoritative state of local player i (in-process server only).
    auto localPlayer = [&](u32 i) -> const sim::PlayerInfo* {
        if (!localServer)
            return nullptr;
        for (const sim::PlayerInfo& p : localServer->sim().players())
            if (p.name == cc.localPlayerNames[i])
                return &p;
        return nullptr;
    };
    enum class HudMode : u8 { Compact, Detailed, Off };
    std::vector<HudMode> hudModes(args.players, args.hud ? HudMode::Compact : HudMode::Off);
    std::vector<render::View> hudViews;
    std::vector<platform::InputSnapshot> inputs;
    constexpr f64 kAutosaveSeconds = 60.0;
    f64 gameTime = 0.0;
    f64 sinceSave = 0.0;
    auto saveWorld = [&] {
        if (localServer && args.save)
            localServer->sim().save();
    };

    Stopwatch frameTimer;
    for (u64 frame = 0; args.frames == 0 || frame < args.frames; ++frame) {
        f64 dt = frameTimer.elapsedSeconds();
        frameTimer.reset();
        if (args.fixedDt || frame == 0)
            dt = 1.0 / 60.0;
        dt = std::min(dt, 0.25); // a debugger pause is not a quarter hour of physics
        gameTime += dt;

        const platform::FrameEvents ev = window->pollEvents();
        if (ev.quitRequested)
            break;
        if (ev.resized)
            renderer->resize(ev.framebufferWidth, ev.framebufferHeight);

        if (localServer)
            localServer->update(dt);
        sinceSave += dt;
        if (sinceSave >= kAutosaveSeconds) {
            sinceSave = 0.0;
            saveWorld();
        }

        const std::span<const platform::InputSnapshot> raw = window->inputs();
        inputs.assign(raw.begin(), raw.end());
        inputs.resize(args.players);
        u32 mousePlayer = ~0u; // the local player on keyboard and mouse, if any
        for (u32 i = 0; i < args.players; ++i) {
            platform::InputSnapshot& in = inputs[i];
            if (in.wasPressed(platform::Action::ToggleDebugOverlay))
                hudModes[i] = static_cast<HudMode>((static_cast<u8>(hudModes[i]) + 1) % 3);
            if (agentInput && i == 0) {
                in = agentInput->input(localServer ? &localServer->sim() : nullptr, localPlayer(0),
                                       static_cast<f32>(dt));
                continue;
            }
            if (args.autopilot) {
                in = autopilot.input(i, gameTime, static_cast<f32>(dt));
                continue;
            }
            if (in.device != platform::DeviceKind::KeyboardMouse || !interactive)
                continue;
            mousePlayer = i;
            if (inventoryUi && inventoryUi->isOpen(i))
                continue; // the inventory screen uses the free pointer and its clicks
            if (in.wasPressed(platform::Action::Pause) && window->isMouseCaptured()) {
                window->setMouseCaptured(false);
            } else if (!window->isMouseCaptured()) {
                // The free mouse is for the desktop: a click only takes it back.
                if (in.wasPressed(platform::Action::Break) || in.wasPressed(platform::Action::Place))
                    window->setMouseCaptured(true);
                in.look = vec2(0.0f);
                in.pressed.reset();
            }
        }

        if (inventoryUi)
            for (u32 i = 0; i < args.players; ++i)
                inventoryUi->handleInput(i, inputs[i], static_cast<f32>(dt));
        // The inventory screen frees the mouse pointer; closing it takes it back.
        if (inventoryUi && interactive && mousePlayer < args.players) {
            const bool open = inventoryUi->isOpen(mousePlayer);
            if (open && window->isMouseCaptured())
                window->setMouseCaptured(false);
            else if (!open && inventoryWasOpen && !window->isMouseCaptured())
                window->setMouseCaptured(true);
            inventoryWasOpen = open;
        }

        const uvec2 fb = window->framebufferSize();
        const f32 aspect = fb.y > 0 ? static_cast<f32>(fb.x) / static_cast<f32>(fb.y) : 1.0f;
        auto views = gameClient.frame(static_cast<f32>(dt), inputs, aspect);
        if (gameClient.state() == client::ClientState::Disconnected && !localServer) {
            DC_LOG_ERROR("lost the connection to the server");
            break;
        }
        if (args.stressJobs) {
            DC_PROFILE_ZONE_NAMED("stress jobs");
            stressData.resize(1u << 16);
            auto h = jobs.parallelFor(static_cast<u32>(stressData.size()), 1024, [&](u32 b, u32 e) {
                for (u32 i = b; i < e; ++i)
                    stressData[i] = std::sin(stressData[i] + static_cast<f32>(i));
            });
            jobs.wait(h);
        }

        // Coordinate HUD per view: the server's copy of the player when it is
        // in-process (position, water, what is underfoot), else the camera.
        hudViews.assign(views.begin(), views.end());
        for (u32 i = 0; i < hudViews.size() && i < hudModes.size(); ++i) {
            if (hudModes[i] == HudMode::Off)
                continue;
            const sim::PlayerInfo* p = localPlayer(i);
            hudViews[i].hudText = game::hudFor(hudViews[i], localServer ? &localServer->sim() : nullptr, p, blocks,
                                               agentInput && i == 0 ? &agentInput->agent() : nullptr,
                                               hudModes[i] == HudMode::Detailed);
        }
        uiQuads.clear();
        if (content) {
            statuses.clear();
            for (u32 i = 0; i < args.players; ++i) {
                statuses.push_back(gameClient.status(i));
                hiddenFlags[i] = inventoryUi && inventoryUi->isOpen(i);
            }
            combatHud.build(fb, static_cast<f32>(dt), statuses, std::span<const bool>(hiddenFlags.get(), args.players),
                            uiQuads);
        }
        if (inventoryUi)
            inventoryUi->build(fb, static_cast<f32>(dt), uiQuads);
        renderer->setUiQuads(uiQuads);
        renderer->render(hudViews);

        tools::FrameStats stats = tools::latestFrameStats();
        stats.frameMs = static_cast<f32>(dt * 1000.0);
        tools::publishFrameStats(stats);
        DC_PROFILE_PLOT("frame ms", dt * 1000.0);

        tools::drawOverlay();
        DC_PROFILE_FRAME();
    }
    tools::unregisterPanel(jobsPanel);
    saveWorld();

    DC_LOG_INFO("client exiting cleanly");
    return EXIT_SUCCESS;
}
