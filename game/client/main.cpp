// Dante's Cube client. Always runs a server: in-process over loopback for
// single player and split screen, or a remote one over the network (WS8).
//
//   dantes_cube [--players N] [--frames N] [--connect host:port] [--overlay] [--stress-jobs]
//     --overlay      show the ImGui debug overlay from the first frame
//     --stress-jobs  run a parallel dummy workload every frame (profiler demo)

#include <atomic>
#include <charconv>
#include <cmath>
#include <vector>
#include <format>
#include <cstdlib>
#include <string_view>

#include "blocks.hpp"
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
    bool overlay = false;
    bool stressJobs = false;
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
        else if (k == "--overlay")
            a.overlay = true;
        else if (k == "--stress-jobs")
            a.stressJobs = true;
        else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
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

    auto window = platform::Window::create({});
    if (!window) {
        DC_LOG_ERROR("could not create a window");
        return EXIT_FAILURE;
    }
    auto renderer = render::Renderer::create(*window);
    renderer->loadBlockTextures(blocks.textureNames(), fs::executableDir() / "assets" / "textures" / "blocks");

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

    // Local server over loopback unless connecting to a remote one.
    net::LoopbackNetwork loopback;
    std::unique_ptr<sim::Server> localServer;
    std::unique_ptr<net::Transport> clientTransport;
    if (args.connect.empty()) {
        localServer = std::make_unique<sim::Server>(blocks, sim::ServerConfig{}, loopback.createServer());
        clientTransport = loopback.connectClient();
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
    client::Client gameClient({&blocks, renderer.get(), &jobs, std::move(clientTransport)}, cc);

    // A headless build (null window) has no way to close, so cap it.
    if (window->isHeadless() && args.frames == 0)
        args.frames = 60;

    Stopwatch frameTimer;
    for (u64 frame = 0; args.frames == 0 || frame < args.frames; ++frame) {
        const f64 dt = frameTimer.elapsedSeconds();
        frameTimer.reset();

        const platform::FrameEvents ev = window->pollEvents();
        if (ev.quitRequested)
            break;
        if (ev.resized)
            renderer->resize(ev.framebufferWidth, ev.framebufferHeight);

        if (localServer)
            localServer->update(dt);

        const uvec2 fb = window->framebufferSize();
        const f32 aspect = fb.y > 0 ? static_cast<f32>(fb.x) / static_cast<f32>(fb.y) : 1.0f;
        auto views = gameClient.frame(static_cast<f32>(dt), window->inputs(), aspect);
        if (args.stressJobs) {
            DC_PROFILE_ZONE_NAMED("stress jobs");
            stressData.resize(1u << 16);
            auto h = jobs.parallelFor(static_cast<u32>(stressData.size()), 1024, [&](u32 b, u32 e) {
                for (u32 i = b; i < e; ++i)
                    stressData[i] = std::sin(stressData[i] + static_cast<f32>(i));
            });
            jobs.wait(h);
        }

        renderer->render(views);

        tools::FrameStats stats = tools::latestFrameStats();
        stats.frameMs = static_cast<f32>(dt * 1000.0);
        tools::publishFrameStats(stats);
        DC_PROFILE_PLOT("frame ms", dt * 1000.0);

        tools::drawOverlay();
        DC_PROFILE_FRAME();
    }
    tools::unregisterPanel(jobsPanel);

    DC_LOG_INFO("client exiting cleanly");
    return EXIT_SUCCESS;
}
