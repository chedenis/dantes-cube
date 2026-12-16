// Dante's Cube headless dedicated server. Links no window, GPU or input code.
//
//   dantes_cube_server [--port N] [--ticks N] [--fast] [--save DIR]
//     --ticks N   stop after N sim ticks (0 = run forever)
//     --fast      do not sleep between ticks (tests)
//     --creative  no inventories: players place any block
//     --cheats    players may run cheat commands (/give, /tp, /gamerule ...)
//     --difficulty peaceful|easy|normal|hard   (a new world; saved worlds keep theirs)
//     --hardcore  one life: dying makes a player a spectator (a new world; saved worlds keep theirs)
//     --gamemode survival|creative|spectator   what players new to the world start in
//
// Lines typed on stdin run as server commands (/help lists them; the console
// may always cheat). Chat is printed to the log.

#include <algorithm>
#include <charconv>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <string_view>

#include "blocks.hpp"
#include "item_content.hpp"
#include "nature_features.hpp"
#include "settlements.hpp"
#include "discoveries.hpp"
#include "hell.hpp"
#include "structures.hpp"
#include "town_ground.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/core/time.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"

int main(int argc, char** argv) {
    using namespace dc;
    u64 ticks = 0;
    u64 port = net::kDefaultPort;
    bool fast = false;
    bool creative = false;
    sim::ServerConfig config;

    for (int i = 1; i < argc; ++i) {
        std::string_view k = argv[i];
        auto num = [&](u64& out) {
            if (i + 1 >= argc)
                return false;
            std::string_view s = argv[++i];
            auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
            return ec == std::errc{} && p == s.data() + s.size();
        };
        if (k == "--ticks" && num(ticks)) {
        } else if (k == "--port" && num(port) && port <= 65535) {
        } else if (k == "--fast") {
            fast = true;
        } else if (k == "--creative") {
            creative = true;
        } else if (k == "--cheats") {
            config.sim.cheats = true;
        } else if (k == "--hardcore") {
            config.sim.hardcore = true;
        } else if (k == "--gamemode" && i + 1 < argc && world::parseGameMode(argv[i + 1])) {
            config.sim.gameMode = *world::parseGameMode(argv[++i]);
        } else if (k == "--difficulty" && i + 1 < argc && world::parseDifficulty(argv[i + 1])) {
            config.sim.difficulty = *world::parseDifficulty(argv[++i]);
        } else if (k == "--save" && i + 1 < argc) {
            config.sim.saveDir = argv[++i];
        } else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return EXIT_FAILURE;
        }
    }

    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);
    std::shared_ptr<game::DiscoveryPass> discoveries;
    config.sim.advancements = game::loadGameAdvancements();
    // Terrain loads and generates on background threads, so a tick never waits on it.
    config.sim.chunkWorkerThreads = std::clamp(std::thread::hardware_concurrency() / 2u, 1u, 4u);
    config.sim.growth = game::makeGameGrowth(blocks); // saplings grow into trees, crops ripen
    { // nature first (keeping off town and ruin ground), then towns (their villagers live
      // there), then structures: dungeons, mineshafts, ruins, catacombs behind crypt gates
        auto towns = std::make_shared<game::TownPass>(blocks);
        auto structures = std::make_shared<game::StructurePass>(blocks, towns);
        discoveries = std::make_shared<game::DiscoveryPass>(blocks, towns, structures); // docs/discoveries.md
        config.sim.featurePasses.push_back(
            game::makeNatureFeatures(blocks, game::worldReservedGround(towns, structures, discoveries)));
        config.sim.featurePasses.push_back(towns);
        config.sim.featurePasses.push_back(discoveries);
        config.sim.featurePasses.push_back(structures);
        // The bottom of hell: abyss floor, the Hollow King's lair and hell fortresses.
        auto hell = std::make_shared<game::HellPass>(blocks);
        config.sim.featurePasses.push_back(hell);
        config.sim.generatedSigns = game::combineSignSources(game::townSignSource(towns), game::hellSignSource(hell));
        config.sim.generatedChests = game::combineChestSources(
            game::combineChestSources(game::structureChestSource(structures), game::hellChestSource(hell)),
            game::discoveryChestSource(discoveries));
        config.sim.spawners = game::hellSpawnerRules(blocks);
        config.sim.bossLair = hell->lair(config.sim.seed, config.sim.generator);
        config.sim.settlements = game::makeTownSettlements(towns, blocks, config.sim.seed, config.sim.generator);
    }
    if (!creative) {
        config.sim.content = game::loadGameContent(blocks);
        if (!config.sim.content) {
            DC_LOG_ERROR("cannot load item content (run with --creative to play without it)");
            return EXIT_FAILURE;
        }
    }

    auto transport = net::createGnsServer(static_cast<u16>(port));
    if (!transport)
        DC_LOG_WARN("no network transport; running the simulation without clients");

    int code = EXIT_SUCCESS;
    {
        sim::Server server(blocks, config, std::move(transport));
        game::DiscoveryWatcher watcher(discoveries, blocks); // "You found ...", sulfur fumes, molten glass
        DC_LOG_INFO("Dante's Cube server running at {} Hz on port {}", config.sim.tickRateHz, port);

        // Console: a reader thread queues stdin lines; the loop runs them between ticks.
        // Shared with the (detached) reader, so it stays valid if a line arrives during shutdown.
        struct Console {
            std::mutex mutex;
            std::vector<std::string> lines;
        };
        auto console = std::make_shared<Console>();
        std::thread([console] {
            std::string line;
            while (std::getline(std::cin, line)) {
                const std::lock_guard lock(console->mutex);
                console->lines.push_back(line);
            }
        }).detach();

        const f64 step = 1.0 / config.sim.tickRateHz;
        Stopwatch clock;
        while (ticks == 0 || server.sim().currentTick() < ticks) {
            std::vector<std::string> lines;
            {
                const std::lock_guard lock(console->mutex);
                lines.swap(console->lines);
            }
            for (const std::string& line : lines) {
                if (line.find_first_not_of(' ') == std::string::npos)
                    continue;
                const sim::CommandResult r = server.sim().runCommand(net::kInvalidPlayer, line);
                for (const std::string& t : r.replies)
                    DC_LOG_INFO("{}", t);
                for (const std::string& t : r.errors)
                    DC_LOG_WARN("{}", t);
            }
            if (fast) {
                server.update(step);
                watcher.update(server.sim(), static_cast<f32>(step));
            } else {
                const f64 elapsed = clock.elapsedSeconds();
                server.update(elapsed);
                watcher.update(server.sim(), static_cast<f32>(elapsed));
                clock.reset();
                sleepFor(step * 0.5);
            }
            DC_PROFILE_FRAME();
        }

        DC_LOG_INFO("server stopped at tick {}", server.sim().currentTick());
        code = server.sim().save() ? EXIT_SUCCESS : EXIT_FAILURE;
    } // the server tells clients goodbye here
    // The console reader may be blocked in getline holding stdin's lock,
    // which a normal exit() would wait on forever: leave without it.
    std::fflush(stdout);
    std::fflush(stderr);
    std::_Exit(code);
}
