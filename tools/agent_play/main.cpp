// dc_agent: plays Dante's Cube with no window. Runs the real server sim
// (terrain, trees, towns, fluids, creatures) and drives one player with the
// agent (game/agent): route planning, digging, swimming and stuck recovery.
//
// Play from a shell, one batch of commands at a time:
//   dc_agent --world saves/agent --cmd "goto ~20 ~ ~0" --cmd map
//   echo "dig ~1 ~-1 ~0" | dc_agent --world saves/agent --stdin
// Each run loads the world and the player from --world and saves them on
// exit, so the next run carries on where this one stopped. Output is one JSON
// object per line: every agent event, then the final state (see
// game/agent/report.hpp). --text prints readable lines instead.
//
// Regression trials over generated terrain:
//   dc_agent --trials [--seeds 1,2,3] [--report FILE] [--only NAME] [--text: print every script]
// For each seed it builds a fresh world and runs scenarios from spawn: walks
// in four directions, swimming into the nearest lake or sea and back out,
// digging into a 3-deep hole and climbing out, and a trip into a cave. It
// prints where the agent got stuck and why, and exits 1 if any scenario failed.
//
//   --seed N         world seed (default: the game's)
//   --world DIR      load/save world and player here (default: none, fresh world)
//   --script FILE    commands from a file
//   --cmd TEXT       one command (repeatable)
//   --stdin          commands from standard input
//   --max-seconds S  game seconds per command batch before giving up (default 300)
//   --state-every S  also print the state every S game seconds while running
//   --text           human-readable output
//   --flat           flat test world (no caves, water or towns)

#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "agent.hpp"
#include "blocks.hpp"
#include "dc/core/log.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/coords.hpp"
#include "nature_features.hpp"
#include "report.hpp"
#include "settlements.hpp"
#include "sim_driver.hpp"
#include "towns.hpp"

using namespace dc;

namespace {

struct Args {
    bool seedSet = false;
    u64 seed = 0;
    std::filesystem::path world;
    std::vector<std::string> commands;
    bool readStdin = false;
    f32 maxSeconds = 300.0f;
    f32 stateEvery = 0.0f;
    bool text = false;
    bool flat = false;
    bool trials = false;
    std::vector<u64> seeds{1, 2, 3, 4, 5};
    std::filesystem::path report;
    std::string only; // trials: only scenarios whose name contains this
};

bool parseU64(std::string_view s, u64& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

bool parseArgs(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        u64 v = 0;
        if (k == "--seed" && parseU64(next(), v)) {
            a.seed = v;
            a.seedSet = true;
        } else if (k == "--world")
            a.world = std::string(next());
        else if (k == "--script") {
            std::ifstream f{std::string(next())};
            if (!f) {
                DC_LOG_ERROR("cannot read the script");
                return false;
            }
            std::stringstream ss;
            ss << f.rdbuf();
            std::string line;
            while (std::getline(ss, line))
                a.commands.push_back(line);
        } else if (k == "--cmd")
            a.commands.emplace_back(next());
        else if (k == "--stdin")
            a.readStdin = true;
        else if (k == "--max-seconds" && parseU64(next(), v) && v > 0)
            a.maxSeconds = static_cast<f32>(v);
        else if (k == "--state-every" && parseU64(next(), v))
            a.stateEvery = static_cast<f32>(v);
        else if (k == "--text")
            a.text = true;
        else if (k == "--flat")
            a.flat = true;
        else if (k == "--trials")
            a.trials = true;
        else if (k == "--seeds") {
            a.seeds.clear();
            std::string_view s = next();
            while (!s.empty()) {
                const usize comma = s.find(',');
                if (!parseU64(s.substr(0, comma), v)) {
                    DC_LOG_ERROR("--seeds wants numbers separated by commas");
                    return false;
                }
                a.seeds.push_back(v);
                s = comma == std::string_view::npos ? std::string_view{} : s.substr(comma + 1);
            }
        } else if (k == "--report")
            a.report = std::string(next());
        else if (k == "--only")
            a.only = std::string(next());
        else {
            DC_LOG_ERROR("unknown or invalid argument '{}'", k);
            return false;
        }
    }
    return true;
}

sim::SimConfig makeConfig(const world::BlockRegistry& blocks, const Args& args, std::optional<u64> seed) {
    sim::SimConfig sc;
    if (seed)
        sc.seed.value = *seed;
    sc.spawnCreatures = false; // a wolf pushing the player around is not what trials measure
    if (args.flat) {
        sc.generator.seaLevel = -1; // flat, cave-free: top block at y = -1, spawn at y = 0
        sc.generator.surfaceAmplitude = 0;
        sc.generator.caveDensity = 0.0f;
        sc.generator.lakeDensity = 0.0f;
        sc.generator.lavaPoolDensity = 0.0f;
        return sc;
    }
    sc.featurePasses.push_back(game::makeNatureFeatures(blocks));
    sc.growth = game::makeGameGrowth(blocks);
    auto towns = std::make_shared<game::TownPass>(blocks);
    sc.featurePasses.push_back(towns);
    sc.generatedSigns = game::townSignSource(towns);
    sc.settlements = game::makeTownSettlements(towns, blocks, sc.seed, sc.generator);
    return sc;
}

world::BlockId placeBlockOf(const world::BlockRegistry& blocks) {
    for (std::string_view name : {"cobblestone", "dirt", "stone"})
        if (auto id = blocks.find(name))
            return *id;
    return 1;
}

// Ticks with no commands until the chunks around the player are generated.
void warmUp(sim::Sim& sim, net::PlayerId player) {
    for (int i = 0; i < 600; ++i) {
        sim.tick({});
        const sim::PlayerInfo* p = sim.player(player);
        if (i >= 30 && p && p->move.onGround) {
            bool loaded = true;
            for (const world::ChunkCoord& c : sim.chunksNear(player))
                if (!sim.world().hasChunk(c) && glm::length(vec3(c.v - world::chunkOf(world::voxelAt(p->move.position)).v)) < 3.0f)
                    loaded = false;
            if (loaded)
                return;
        }
    }
}

void printEvents(agent::Agent& agent, bool text) {
    for (const agent::AgentEvent& e : agent.takeEvents()) {
        if (text)
            std::cout << std::format("[{:7.2f}] {:8} {}\n", e.time, e.kind, e.text);
        else
            std::cout << agent::eventJson(e) << '\n';
    }
    std::cout.flush();
}

// ---- play ----------------------------------------------------------------------

int play(const Args& args, const world::BlockRegistry& blocks) {
    sim::SimConfig sc = makeConfig(blocks, args, args.seedSet ? std::optional<u64>(args.seed) : std::nullopt);
    sc.saveDir = args.world;
    sim::Sim sim(blocks, sc);
    const net::PlayerId player = sim.addPlayer("Agent");
    warmUp(sim, player);

    agent::Agent agent(blocks);
    agent::SimDriver driver(sim, player, agent, placeBlockOf(blocks));
    auto printState = [&] {
        const agent::Observation obs = driver.observation();
        if (args.text)
            std::cout << agent::hudText(obs, &sim.world(), blocks, &agent, {true, true}) << '\n';
        else
            std::cout << agent::stateJson(obs, sim.world(), blocks, &agent, agent.time(), sim.currentTick()) << '\n';
    };
    auto run = [&] {
        const u32 ticks = static_cast<u32>(args.maxSeconds / sim.tickSeconds());
        const u32 every = args.stateEvery > 0.0f ? std::max(1u, static_cast<u32>(args.stateEvery / sim.tickSeconds())) : 0u;
        for (u32 i = 0; i < ticks && !agent.idle(); ++i) {
            const net::PlayerCommand c = driver.step();
            sim.tick({&c, 1});
            printEvents(agent, args.text);
            if (every && (i + 1) % every == 0)
                printState();
        }
        if (!agent.idle()) {
            std::cout << (args.text ? "time limit reached; stopping\n" : "{\"type\":\"timeout\"}\n");
            agent.stop();
        }
        printEvents(agent, args.text);
    };

    for (const std::string& line : args.commands)
        if (!agent.enqueueScript(line))
            printEvents(agent, args.text);
    run();
    if (args.readStdin) {
        std::string line;
        while (std::getline(std::cin, line)) {
            if (line == "state") {
                printState();
                continue;
            }
            if (line == "quit" || line == "exit")
                break;
            agent.enqueueScript(line);
            run();
            printState();
        }
    }
    printState();
    if (!args.world.empty())
        sim.save();
    return EXIT_SUCCESS;
}

// ---- trials --------------------------------------------------------------------

struct Scenario {
    std::string name;
    std::vector<std::string> commands;
};

struct TrialResult {
    u64 seed = 0;
    std::string scenario;
    bool ok = false;
    u32 stuck = 0;
    f32 seconds = 0.0f;
    f32 secondsInWater = 0.0f;
    std::vector<agent::AgentEvent> problems; // stuck and failed events
};

// Feet cell of the highest dry standable spot in a column near `y`, if any.
std::optional<ivec3> surfaceAt(const agent::TerrainView& t, i32 x, i32 z, i32 y) {
    for (i32 dy = 24; dy >= -24; --dy) {
        const ivec3 c(x, y + dy, z);
        if (t.at(c) == agent::Terrain::Bedrock && dy < 0)
            return std::nullopt;
        if (t.standable(c) && t.at(c) == agent::Terrain::Open && t.supports(c - ivec3(0, 1, 0))) {
            // Ground, not a tree top.
            // Natural ground or a road, not a tree top or a roof.
            const std::string& below = t.registry().info(t.block(c - ivec3(0, 1, 0))).name;
            for (std::string_view ground : {"grass", "dirt", "sand", "stone", "gravel", "snow", "clay", "road", "path", "moss"})
                if (below.find(ground) != std::string::npos)
                    return c;
            return std::nullopt;
        }
    }
    return std::nullopt;
}

std::vector<Scenario> findScenarios(const sim::Sim& sim, const world::BlockRegistry& blocks, vec3 spawn) {
    const agent::TerrainView t(sim.world(), blocks);
    const ivec3 s = agent::feetCell(spawn);
    std::vector<Scenario> out;
    auto cmd = [](ivec3 c) { return std::format("{} {} {}", c.x, c.y, c.z); };

    // Walks: 28 m out in four directions and back.
    static constexpr std::pair<ivec2, std::string_view> kDirs[4] = {
        {{0, -28}, "north"}, {{28, 0}, "east"}, {{0, 28}, "south"}, {{-28, 0}, "west"}};
    for (const auto& [d, name] : kDirs) {
        for (i32 extra = 0; extra <= 12; extra += 2) { // step further out past houses and trees
            const ivec2 at = d + glm::sign(d) * extra;
            if (auto g = surfaceAt(t, s.x + at.x, s.z + at.y, s.y)) {
                out.push_back({std::format("walk-{}", name), {"goto " + cmd(*g), "goto " + cmd(s)}});
                break;
            }
        }
    }

    // Shore: the nearest open water surface within 48 m; swim to a cell 2 m
    // from shore, then out to dry land on the far side of the spawn.
    std::optional<ivec3> water;
    f32 best = 1e9f;
    for (i32 dz = -48; dz <= 48; dz += 2)
        for (i32 dx = -48; dx <= 48; dx += 2) {
            for (i32 dy = 12; dy >= -16; --dy) {
                const ivec3 c(s.x + dx, s.y + dy, s.z + dz);
                const agent::Terrain here = t.at(c);
                if (here == agent::Terrain::Open)
                    continue;
                if (here == agent::Terrain::Water && t.at(c + ivec3(0, 1, 0)) == agent::Terrain::Open &&
                    t.at(c - ivec3(0, 1, 0)) == agent::Terrain::Water && t.at(c - ivec3(0, 2, 0)) == agent::Terrain::Water) {
                    const f32 dist = glm::length(vec2(static_cast<f32>(dx), static_cast<f32>(dz)));
                    if (dist < best && dist > 6.0f) {
                        best = dist;
                        water = c;
                    }
                }
                break;
            }
        }
    if (water) {
        // Into the water 3 cells past the first water cell along the line, then back to spawn.
        out.push_back({"shore-swim", {"goto " + cmd(*water), "wait 2", "goto " + cmd(s)}});
        // Dive to the bottom and come back up and out.
        ivec3 bottom = *water;
        while (t.at(bottom - ivec3(0, 1, 0)) == agent::Terrain::Water && bottom.y > water->y - 12)
            bottom.y -= 1;
        if (bottom.y < water->y - 1)
            out.push_back({"lake-dive", {"goto " + cmd(*water), "goto " + cmd(bottom), "goto " + cmd(s)}});
    }

    // Steep bank: a water surface cell next to a wall two or more blocks
    // high; swim there and climb out onto the land above it.
    {
        std::optional<std::pair<ivec3, ivec3>> bank;
        f32 bankDist = 1e9f;
        static constexpr ivec3 kSides[4] = {{1, 0, 0}, {-1, 0, 0}, {0, 0, 1}, {0, 0, -1}};
        for (i32 dz = -48; dz <= 48; ++dz)
            for (i32 dx = -48; dx <= 48; ++dx) {
                const f32 dist = glm::length(vec2(static_cast<f32>(dx), static_cast<f32>(dz)));
                if (dist >= bankDist || dist < 4.0f)
                    continue;
                for (i32 dy = 12; dy >= -16; --dy) {
                    const ivec3 c(s.x + dx, s.y + dy, s.z + dz);
                    const agent::Terrain here = t.at(c);
                    if (here == agent::Terrain::Open)
                        continue;
                    if (here == agent::Terrain::Water && t.at(c + ivec3(0, 1, 0)) == agent::Terrain::Open)
                        for (const ivec3& side : kSides) {
                            const ivec3 n = c + side;
                            if (t.supports(n + ivec3(0, 1, 0)) && t.standable(n + ivec3(0, 2, 0)) &&
                                t.at(n + ivec3(0, 2, 0)) == agent::Terrain::Open) {
                                bank = std::pair{c, n + ivec3(0, 2, 0)};
                                bankDist = dist;
                                break;
                            }
                        }
                    break;
                }
            }
        if (bank)
            out.push_back({"steep-bank", {"goto " + cmd(bank->first), "goto " + cmd(bank->second), "goto " + cmd(s)}});
    }

    // Treks: 64 m out on the diagonals, through whatever is there.
    static constexpr std::pair<ivec2, std::string_view> kFar[4] = {
        {{45, -45}, "ne"}, {{45, 45}, "se"}, {{-45, 45}, "sw"}, {{-45, -45}, "nw"}};
    for (const auto& [d, name] : kFar)
        for (i32 extra = 0; extra <= 12; extra += 2) {
            const ivec2 at = d + glm::sign(d) * extra;
            if (auto g = surfaceAt(t, s.x + at.x, s.z + at.y, s.y)) {
                out.push_back({std::format("trek-{}", name), {"goto " + cmd(*g)}});
                break;
            }
        }

    // Hole: dig straight down 3 and climb back out to a spot 6 m away.
    if (auto g = surfaceAt(t, s.x + 6, s.z, s.y)) {
        out.push_back({"hole-dig-pillar", {"goto " + cmd(s), "digdown 3", "goto " + cmd(*g)}});
        out.push_back({"hole-dig-only", {"goto " + cmd(s), "pillar off", "digdown 3", "goto " + cmd(*g), "pillar on"}});
    }

    // Cave: the nearest enclosed air pocket 6-30 m below the surface within 24 m.
    std::optional<ivec3> cave;
    best = 1e9f;
    for (i32 dz = -24; dz <= 24; dz += 3)
        for (i32 dx = -24; dx <= 24; dx += 3) {
            const auto top = surfaceAt(t, s.x + dx, s.z + dz, s.y);
            if (!top)
                continue;
            for (i32 dy = -6; dy >= -30; --dy) {
                const ivec3 c(top->x, top->y + dy, top->z);
                if (t.standable(c) && t.at(c) == agent::Terrain::Open) {
                    const f32 dist = glm::length(vec3(c - s));
                    if (dist < best) {
                        best = dist;
                        cave = c;
                    }
                    break;
                }
            }
        }
    if (cave)
        out.push_back({"cave-trip", {"goto " + cmd(*cave), "goto " + cmd(s)}});
    return out;
}

int trials(const Args& args, const world::BlockRegistry& blocks) {
    std::vector<TrialResult> results;
    for (const u64 seed : args.seeds) {
        // One world per seed for finding scenarios; each scenario then runs in a fresh copy.
        std::vector<Scenario> scenarios;
        vec3 spawn{0.0f};
        {
            sim::Sim probe(blocks, makeConfig(blocks, args, seed));
            const net::PlayerId p = probe.addPlayer("Agent");
            warmUp(probe, p);
            spawn = probe.player(p)->move.position;
            scenarios = findScenarios(probe, blocks, spawn);
        }
        std::cout << std::format("seed {}: spawn {:.1f} {:.1f} {:.1f}, {} scenarios\n", seed, spawn.x, spawn.y, spawn.z,
                                 scenarios.size());
        for (const Scenario& sc : scenarios) {
            if (!args.only.empty() && sc.name.find(args.only) == std::string::npos)
                continue;
            sim::Sim sim(blocks, makeConfig(blocks, args, seed));
            const net::PlayerId player = sim.addPlayer("Agent");
            warmUp(sim, player);
            agent::Agent agent(blocks);
            agent::SimDriver driver(sim, player, agent, placeBlockOf(blocks));
            for (const std::string& c : sc.commands)
                agent.enqueueScript(c);
            TrialResult r;
            r.seed = seed;
            r.scenario = sc.name;
            const bool idle = driver.runUntilIdle(args.maxSeconds);
            if (!idle)
                agent.stop();
            for (agent::AgentEvent& e : agent.takeEvents())
                if (e.kind == "stuck" || e.kind == "failed")
                    r.problems.push_back(std::move(e));
            r.ok = idle && agent.stats().commandsFailed == 0;
            r.stuck = agent.stats().stuck;
            r.seconds = static_cast<f32>(agent.time());
            r.secondsInWater = agent.stats().secondsInWater;
            std::cout << std::format("  {:16} {}  {:6.1f} s  stuck {:2}  in water {:5.1f} s\n", sc.name,
                                     r.ok ? "ok  " : "FAIL", r.seconds, r.stuck, r.secondsInWater);
            if (!r.ok || args.text) {
                std::string script;
                for (const std::string& c : sc.commands)
                    script += (script.empty() ? "" : "; ") + c;
                std::cout << std::format("      script: {}\n", script);
            }
            for (const agent::AgentEvent& e : r.problems)
                std::cout << std::format("      {:6} {}\n", e.kind, e.text);
            if (!idle)
                std::cout << "      timed out\n";
            std::cout.flush();
            results.push_back(std::move(r));
        }
    }
    u32 failed = 0, stuck = 0;
    for (const TrialResult& r : results) {
        failed += r.ok ? 0u : 1u;
        stuck += r.stuck;
    }
    std::cout << std::format("{} scenarios, {} failed, {} stuck events\n", results.size(), failed, stuck);
    if (!args.report.empty()) {
        std::ofstream f(args.report);
        for (const TrialResult& r : results) {
            f << std::format("{{\"seed\":{},\"scenario\":{},\"ok\":{},\"seconds\":{:.1f},\"stuck\":{},\"problems\":[",
                             r.seed, agent::jsonString(r.scenario), r.ok ? "true" : "false", r.seconds, r.stuck);
            for (usize i = 0; i < r.problems.size(); ++i)
                f << (i ? "," : "") << agent::eventJson(r.problems[i]);
            f << "]}\n";
        }
    }
    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

} // namespace

int main(int argc, char** argv) {
    Args args;
    if (!parseArgs(argc, argv, args))
        return EXIT_FAILURE;
    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);
    return args.trials ? trials(args, blocks) : play(args, blocks);
}
