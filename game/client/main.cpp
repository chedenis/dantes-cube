// Dante's Cube client. Always runs a server: in-process over loopback for
// single player and split screen, or a remote one over the network (WS8).
//
// With no arguments it opens on the title screen (menus.hpp): pick or create
// a world, join or host a game, change settings (saved in saves/settings.cfg).
// Any of the world arguments below skip the menu and start that game straight
// away (tests, demos, the agent); --menu shows the title screen anyway.
//
//   dantes_cube [--menu] [--players N] [--frames N] [--connect host:port | --host [port]]
//               [--world DIR] [--seed N] [--no-save] [--size WxH]
//               [--autopilot] [--fixed-dt] [--overlay] [--stress-jobs] [--creative]
//               [--avatar FILE.glb] [--third-person]
//               [--agent SCRIPT|-] [--agent-log FILE|-] [--no-hud] [--mute] [--time T]
//     --menu         start on the title screen even with other arguments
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
//     --mute         no sound device (music and volumes still follow the settings)
//     --time T       set the clock as the world starts: dawn, noon, dusk, midnight or 0..1 (0 = sunrise)
//
// Controls: mouse look, WASD move, Space jump, Ctrl crouch, Shift sprint,
// left click break, right click place, wheel picks the hotbar slot, F5 third person, Esc pauses.
// The HUD in the top-left corner shows where you are: position (X east, Y up,
// Z south), block and chunk, compass facing, the block underfoot; F3 cycles it.
// Broken blocks go into your inventory; E opens crafting (wheel picks a recipe,
// right click crafts, E or left click closes). See docs/crafting.md.

#include <algorithm>
#include <array>
#include <atomic>
#include <thread>
#include <charconv>
#include <cmath>
#include <vector>
#include <format>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>

#include "agent_input.hpp"
#include "autopilot.hpp"
#include "blocks.hpp"
#include "combat_hud.hpp"
#include "explore_hud.hpp"
#include "inventory_ui.hpp"
#include "sign_ui.hpp"
#include "chat_ui.hpp"
#include "progress_ui.hpp"
#include "item_content.hpp"
#include "menus.hpp"
#include "music_zone.hpp"
#include "nature_features.hpp"
#include "server_thread.hpp"
#include "settings.hpp"
#include "settlements.hpp"
#include "sound_events.hpp"
#include "hell.hpp"
#include "structures.hpp"
#include "discoveries.hpp"
#include "town_ground.hpp"
#include "towns.hpp"
#include "worlds.hpp"
#include "dc/audio/audio.hpp"
#include "dc/client/client.hpp"
#include "dc/core/file.hpp"
#include "dc/creatures/catalog.hpp"
#include "dc/core/jobs.hpp"
#include "dc/core/log.hpp"
#include "dc/core/profile.hpp"
#include "dc/core/time.hpp"
#include "dc/net/transport.hpp"
#include "dc/platform/window.hpp"
#include "dc/render/renderer.hpp"
#include "dc/sim/server.hpp"
#include "dc/world/day_cycle.hpp"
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
    bool menu = false;     // --menu
    bool mute = false;     // --mute
    bool direct = false;   // a world argument was given: skip the title screen
    float timeOfDay = -1.0f; // --time: set the clock when the world starts (in-process server only)
};

// --time: dawn, noon, dusk, midnight/night, or a fraction of a day (0 = sunrise).
bool parseTimeOfDay(std::string_view s, float& out) {
    if (s == "dawn") out = dc::world::kSunrise;
    else if (s == "noon" || s == "day") out = dc::world::kNoon;
    else if (s == "dusk") out = dc::world::kSunset;
    else if (s == "midnight" || s == "night") out = dc::world::kMidnight;
    else {
        auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
        return ec == std::errc{} && p == s.data() + s.size() && out >= 0.0f;
    }
    return true;
}

bool parseU64(std::string_view s, dc::u64& out) {
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), out);
    return ec == std::errc{} && p == s.data() + s.size();
}

bool parseArgs(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        std::string_view k = argv[i];
        auto next = [&]() -> std::string_view { return i + 1 < argc ? std::string_view(argv[++i]) : ""; };
        dc::u64 v = 0;
        for (std::string_view w : {"--players", "--frames", "--connect", "--host", "--world", "--seed", "--no-save",
                                   "--autopilot", "--creative", "--agent"})
            if (k == w)
                a.direct = true;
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
        else if (k == "--menu")
            a.menu = true;
        else if (k == "--mute")
            a.mute = true;
        else if (k == "--time" && parseTimeOfDay(next(), a.timeOfDay)) {
        }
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


namespace {

using namespace dc;

// What to start: a local world (optionally hosted) or a remote server.
struct SessionPlan {
    std::string connect;              // non-empty: join this server
    bool host = false;
    u16 hostPort = net::kDefaultPort;
    std::filesystem::path worldDir;
    bool save = true;
    game::WorldOptions options;
    bool seedFromOptions = true;      // false: the Sim's default seed (old command line without --seed)
    std::vector<std::string> names{"Player 1"};
    bool thirdPerson = false;
    u32 renderDistance = 8;           // chunks
    std::filesystem::path avatar;
    bool showLoading = false;
    // Load and generate chunks on background threads. Off for --fixed-dt runs,
    // which advance faster than the wall clock and expect the same world each time.
    bool backgroundChunks = true;
    // Run the in-process server (single player, split screen) on its own thread.
    // Off for --fixed-dt and agent runs, which step the server with each frame
    // and read the Sim directly.
    bool serverThread = true;
};

constexpr f64 kAutosaveSeconds = 60.0;

// One running game. Members are destroyed bottom-up: the inventory screen,
// the client (which tells the server goodbye), then the server and its network.
struct Session {
    std::unique_ptr<net::LoopbackNetwork> loopback;
    std::unique_ptr<sim::Server> server;
    std::unique_ptr<game::DiscoveryWatcher> discoveries; // "You found ...", sulfur fumes, molten glass
    // Set: the server ticks on its own thread (see server_thread.hpp); lock it
    // before touching server->sim(). Goes before the server and the watcher.
    std::unique_ptr<game::ServerThread> serverThread;
    std::shared_ptr<const items::Content> content;
    std::unique_ptr<client::Client> client;
    std::unique_ptr<game::ClientInventoryAccess> access;
    std::unique_ptr<game::SoundingInventoryAccess> soundingAccess; // queues ui.click / ui.craft
    std::unique_ptr<game::InventoryUi> inventoryUi;
    std::unique_ptr<game::ClientSignAccess> signAccess;
    std::unique_ptr<game::SignUi> signUi; // sign text editor (survival and creative)
    std::unique_ptr<game::ClientChatAccess> chatAccess;
    std::unique_ptr<game::ChatUi> chatUi; // chat box and command line
    std::shared_ptr<const items::AdvancementBook> advancements;
    std::unique_ptr<game::ProgressAccess> progressAccess;
    std::unique_ptr<game::ProgressUi> progressUi; // advancements and statistics (L), toasts
    std::vector<std::string> names;
    bool save = false;
    bool online = false;    // other machines share the world (hosting or joined): never paused
    bool loading = false;   // the loading screen is up until the first chunks arrive
    f32 loadingSeconds = 0.0f;
    f64 sinceSave = 0.0;
    bool inventoryWasOpen = false;

    // The server thread reads members declared after it (save, sinceSave): stop it first.
    ~Session() { serverThread.reset(); }

    u32 players() const { return static_cast<u32>(names.size()); }
    void saveWorld() const {
        if (!server || !save)
            return;
        std::unique_lock<std::mutex> hold;
        if (serverThread)
            hold = serverThread->lock();
        server->sim().save();
    }
    // The authoritative state of local player i (in-process server only). With
    // a server thread, only while holding its lock.
    const sim::PlayerInfo* localPlayer(u32 i) const {
        if (!server || i >= names.size())
            return nullptr;
        for (const sim::PlayerInfo& p : server->sim().players())
            if (p.name == names[i])
                return &p;
        return nullptr;
    }
};

std::unique_ptr<Session> startSession(const SessionPlan& plan, const world::BlockRegistry& blocks,
                                      render::Renderer& renderer, JobSystem& jobs,
                                      const std::shared_ptr<const items::Content>& gameContent,
                                      std::vector<game::UiSound>& uiSounds, std::string& error) {
    auto s = std::make_unique<Session>();
    s->names = plan.names;
    s->save = plan.save && plan.connect.empty();
    s->online = plan.host || !plan.connect.empty();
    s->loading = plan.showLoading;
    const game::WorldOptions& o = plan.options;
    // Items and recipes; without them (creative) blocks are free.
    if (o.mode != game::GameMode::Creative)
        s->content = gameContent;

    std::unique_ptr<net::Transport> clientTransport;
    if (plan.connect.empty()) {
        sim::ServerConfig sc;
        sc.sim.content = s->content;
        if (plan.seedFromOptions)
            sc.sim.seed.value = o.seed;
        sc.sim.generator = o.generator;
        sc.sim.spawnCreatures = o.creatures;
        sc.sim.difficulty = o.difficulty;
        sc.sim.cheats = o.cheats;
        sc.sim.hardcore = o.mode == game::GameMode::Hardcore;
        if (o.mode == game::GameMode::Creative)
            sc.sim.gameMode = world::GameMode::Creative; // can't be hurt, flies with a double jump
        s->advancements = game::loadGameAdvancements();
        sc.sim.advancements = s->advancements;
        sc.sim.viewRadiusChunks = static_cast<i32>(plan.renderDistance);
        // Terrain loads off the frame thread; a few threads, leaving the rest for meshing jobs.
        if (plan.backgroundChunks)
            sc.sim.chunkWorkerThreads = std::clamp(std::thread::hardware_concurrency() / 4u, 1u, 3u);
        sc.sim.growth = game::makeGameGrowth(blocks); // saplings grow into trees, crops ripen
        // Nature first (keeping off town ground), then towns; their villagers live there.
        // Then structures: dungeons, mineshafts, ruins, catacombs behind the crypt gates.
        std::shared_ptr<game::TownPass> towns;
        if (o.towns)
            towns = std::make_shared<game::TownPass>(blocks);
        std::shared_ptr<game::StructurePass> structures;
        if (o.structures)
            structures = std::make_shared<game::StructurePass>(blocks, towns);
        // Discoverable areas (docs/discoveries.md) come with nature: rare colourful places.
        std::shared_ptr<game::DiscoveryPass> discoveries;
        if (o.nature)
            discoveries = std::make_shared<game::DiscoveryPass>(blocks, towns, structures);
        if (o.nature)
            sc.sim.featurePasses.push_back(
                game::makeNatureFeatures(blocks, game::worldReservedGround(towns, structures, discoveries)));
        if (towns) {
            sc.sim.featurePasses.push_back(towns);
            sc.sim.generatedSigns = game::townSignSource(towns);
            if (o.creatures)
                sc.sim.settlements = game::makeTownSettlements(towns, blocks, sc.sim.seed, sc.sim.generator);
        }
        if (discoveries) {
            sc.sim.featurePasses.push_back(discoveries);
            sc.sim.generatedChests = game::discoveryChestSource(discoveries);
            s->discoveries = std::make_unique<game::DiscoveryWatcher>(discoveries, blocks);
        }
        if (structures) {
            sc.sim.featurePasses.push_back(structures);
            sc.sim.generatedChests = game::combineChestSources(sc.sim.generatedChests, game::structureChestSource(structures));
        }
        { // The bottom of hell (abyss floor and the Hollow King's lair) is always
          // there; hell fortresses come with the other structures.
            game::HellParams hp;
            hp.fortresses = o.structures;
            auto hell = std::make_shared<game::HellPass>(blocks, hp);
            sc.sim.featurePasses.push_back(hell);
            sc.sim.generatedChests = game::combineChestSources(sc.sim.generatedChests, game::hellChestSource(hell));
            sc.sim.generatedSigns = game::combineSignSources(sc.sim.generatedSigns, game::hellSignSource(hell));
            sc.sim.bossLair = hell->lair(sc.sim.seed, sc.sim.generator);
        }
        sc.sim.spawners = game::hellSpawnerRules(blocks);
        if (plan.save)
            sc.sim.saveDir = plan.worldDir;
        if (plan.host) {
            auto serverTransport = net::createGnsServer(plan.hostPort);
            if (!serverTransport) {
                error = std::format("Could not host on port {}.", plan.hostPort);
                return nullptr;
            }
            s->server = std::make_unique<sim::Server>(blocks, sc, std::move(serverTransport));
            clientTransport = net::createGnsClient(std::format("127.0.0.1:{}", plan.hostPort));
            DC_LOG_INFO("hosting on port {}", plan.hostPort);
        } else {
            s->loopback = std::make_unique<net::LoopbackNetwork>();
            s->server = std::make_unique<sim::Server>(blocks, sc, s->loopback->createServer());
            clientTransport = s->loopback->connectClient();
        }
        if (!clientTransport) {
            error = "Could not join the local server.";
            return nullptr;
        }
    } else {
        clientTransport = net::createGnsClient(plan.connect);
        if (!clientTransport) {
            error = std::format("Could not connect to {}.", plan.connect);
            return nullptr;
        }
    }

    client::ClientConfig cc;
    cc.localPlayerNames = plan.names;
    cc.avatarModel = plan.avatar.empty() ? fs::executableDir() / "assets" / "models" / "my_dude.glb" : plan.avatar;
    cc.figureModels = fs::executableDir() / "assets" / "models" / "townsfolk";
    cc.startInThirdPerson = plan.thirdPerson;
    const f32 dist = static_cast<f32>(plan.renderDistance) * static_cast<f32>(world::kChunkSize);
    cc.viewDistanceSingle = dist;
    cc.viewDistanceSplitScreen = dist;
    // A remote server decides survival or creative; assume survival if we have the content.
    const items::Content* content = plan.connect.empty() ? s->content.get() : gameContent.get();
    if (!plan.connect.empty())
        s->content = gameContent;
    s->client = std::make_unique<client::Client>(
        client::ClientDeps{&blocks, &renderer, &jobs, std::move(clientTransport), content}, cc);
    s->access = std::make_unique<game::ClientInventoryAccess>(*s->client);
    s->soundingAccess = std::make_unique<game::SoundingInventoryAccess>(*s->access, uiSounds, content);
    if (content)
        s->inventoryUi = std::make_unique<game::InventoryUi>(*s->soundingAccess, *content, blocks, s->players());
    s->signAccess = std::make_unique<game::ClientSignAccess>(*s->client);
    s->signUi = std::make_unique<game::SignUi>(*s->signAccess, s->players());
    s->signUi->setTextures(blocks);
    s->chatAccess = std::make_unique<game::ClientChatAccess>(*s->client);
    s->chatUi = std::make_unique<game::ChatUi>(*s->chatAccess, s->players());
    if (!s->advancements)
        s->advancements = game::loadGameAdvancements(); // joining a server: the same file names its advancements
    s->progressAccess = std::make_unique<game::ClientProgressAccess>(*s->client);
    s->progressUi = std::make_unique<game::ProgressUi>(*s->progressAccess, s->advancements.get(),
                                                       s->content.get(), &blocks, s->players());
    // Single player: the server ticks on its own thread, so a slow tick never
    // costs a frame. Hosting keeps it on the frame thread (GNS polling stays on one thread).
    if (s->loopback && plan.serverThread) {
        Session* session = s.get();
        s->serverThread = std::make_unique<game::ServerThread>(*s->server, [session](sim::Server& server, f64 seconds) {
            if (session->discoveries)
                session->discoveries->update(server.sim(), static_cast<f32>(seconds));
            session->sinceSave += seconds;
            if (session->sinceSave >= kAutosaveSeconds) {
                session->sinceSave = 0.0;
                if (session->save)
                    server.sim().save();
            }
        });
    }
    return s;
}

// The field of view setting: rescale the projection the camera made at its
// default 75 degrees (only the two focal terms depend on it).
void applyFov(std::span<render::View> views, f32 degrees) {
    const f32 k = std::tan(glm::radians(75.0f) * 0.5f) / std::tan(glm::radians(degrees) * 0.5f);
    for (render::View& v : views) {
        v.projMatrix[0][0] *= k;
        v.projMatrix[1][1] *= k;
    }
}

} // namespace

int main(int argc, char** argv) {
    using namespace dc;
    Args args;
    if (!parseArgs(argc, argv, args))
        return EXIT_FAILURE;

    const std::filesystem::path savesDir = "saves";
    const std::filesystem::path settingsFile = savesDir / "settings.cfg";
    game::GameSettings settings = game::loadSettings(settingsFile);
    if (args.thirdPerson)
        settings.thirdPerson = true;

    world::BlockRegistry blocks;
    game::registerGameBlocks(blocks);

    platform::WindowDesc wd;
    wd.width = args.width;
    wd.height = args.height;
    wd.fullscreen = settings.fullscreen;
    auto window = platform::Window::create(wd);
    if (!window) {
        DC_LOG_ERROR("could not create a window");
        return EXIT_FAILURE;
    }
    render::RendererDesc rd;
    rd.vsync = settings.vsync;
    auto renderer = render::Renderer::create(*window, rd);

    // Items and recipes (loaded once; survival worlds use them).
    std::shared_ptr<const items::Content> gameContent;
    if (!args.autopilot) {
        gameContent = game::loadGameContent(blocks);
        if (!gameContent)
            DC_LOG_WARN("no item content; every world plays in creative mode");
    }
    // Block textures, then the item icons (game::textureLayerNames).
    renderer->loadBlockTextures(game::textureLayerNames(blocks, gameContent.get()),
                                fs::executableDir() / "assets" / "textures" / "blocks");
    auto applySettings = [&] {
        window->setInputSettings(settings.inputSettings());
        window->setBindings(settings.bindings);
        if (window->isFullscreen() != settings.fullscreen && !window->isHeadless())
            window->setFullscreen(settings.fullscreen);
    };
    applySettings();

    // Background music (assets/music/music.cfg): softly on the menus and in game.
    // A headless run (tests, CI) never opens a sound device.
    audio::AudioDesc ad;
    ad.musicDir = fs::executableDir() / "assets" / "music";
    ad.soundDir = fs::executableDir() / "assets" / "sounds";
    ad.silent = window->isHeadless() || args.mute;
    auto sound = audio::AudioEngine::create(ad);

    // Sound effects: what each block sounds like (materials.cfg) and the
    // creature names, both built once for this registry and catalog.
    game::BlockMaterials materials;
    if (const std::optional<std::string> text = fs::readText(ad.soundDir / "materials.cfg")) {
        u32 bad = 0;
        materials = game::BlockMaterials::parse(*text, &bad);
        if (bad > 0)
            DC_LOG_WARN("materials.cfg: {} bad lines skipped", bad);
    } else {
        DC_LOG_WARN("no {}; block sounds use their plain names", (ad.soundDir / "materials.cfg").string());
    }
    materials.resolve(blocks);
    const std::vector<std::string> archetypes = game::archetypeNames(creatures::defaultCatalog());
    std::string soundNameBuffer;
    soundNameBuffer.reserve(64);
    std::vector<audio::Listener> listeners;
    std::vector<game::UiSound> uiSounds;
    game::ScreenSounds screenSounds;
    std::array<bool, platform::kMaxLocalPlayers> screenOpen{};
    auto applyVolumes = [&] {
        sound->setVolumes({settings.masterVolume, settings.musicVolume, settings.effectsVolume});
    };
    applyVolumes();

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

    // A headless build (null window) has no way to close, so cap it.
    if (window->isHeadless() && args.frames == 0)
        args.frames = 60;
    const bool useAgent = !args.agentScript.empty();
    const bool interactive = !window->isHeadless() && !args.autopilot && !useAgent;
    const bool startOnMenu = args.menu || (!args.direct && interactive);

    game::Menus menus(blocks, settings, savesDir, settingsFile);
    game::MenuInputReader menuInput;
    std::unique_ptr<Session> session;
    game::CombatHud combatHud;
    // Compass, clock, map and spyglass (explore_hud.hpp).
    game::ExploreHud exploreHud;
    const game::MapPalette mapPalette(blocks);
    std::vector<game::ExplorePlayer> explorePlayers;
    std::vector<u32> armorPoints; // per local player, for the HUD
    std::vector<client::PlayerStatus> statuses;
    std::array<bool, platform::kMaxLocalPlayers> hiddenFlags{};

    using HudMode = game::HudSetting;
    std::vector<HudMode> hudModes;
    auto resetHud = [&](u32 players) {
        hudModes.assign(players, args.hud ? settings.hud : HudMode::Off);
    };

    // The old command line: start the world it names right away.
    auto planFromArgs = [&] {
        SessionPlan plan;
        plan.connect = args.connect;
        plan.host = args.host;
        plan.hostPort = args.hostPort;
        plan.worldDir = args.worldDir;
        plan.save = args.save;
        if (std::optional<game::WorldOptions> o = game::readWorldOptions(args.worldDir); o && args.save)
            plan.options = *o;
        plan.seedFromOptions = args.seedSet;
        if (args.seedSet)
            plan.options.seed = args.seed;
        if (args.creative || args.autopilot || !gameContent)
            plan.options.mode = game::GameMode::Creative;
        plan.names.clear();
        for (u32 i = 0; i < args.players; ++i)
            plan.names.push_back(std::format("Player {}", i + 1));
        plan.thirdPerson = settings.thirdPerson;
        plan.renderDistance = settings.renderDistance;
        plan.avatar = args.avatar;
        plan.backgroundChunks = !args.fixedDt;
        plan.serverThread = !args.fixedDt && args.agentScript.empty();
        return plan;
    };
    auto planFromMenu = [&](const game::MenuRequest& req) {
        SessionPlan plan;
        plan.host = req.host;
        plan.connect = req.address;
        plan.worldDir = req.worldDir;
        plan.options = req.options;
        if (!gameContent)
            plan.options.mode = game::GameMode::Creative;
        plan.names.clear();
        for (u32 i = 0; i < settings.splitScreenPlayers; ++i)
            plan.names.push_back(settings.localPlayerName(i));
        plan.thirdPerson = settings.thirdPerson;
        plan.renderDistance = settings.renderDistance;
        plan.avatar = args.avatar;
        plan.showLoading = true;
        return plan;
    };
    auto endSession = [&] {
        if (!session)
            return;
        session->saveWorld();
        session.reset();
        screenSounds = {};
        renderer->setEntityBoxes({});
        renderer->setModelInstances({});
        renderer->setWorldQuads({});
    };
    // A world from the menu starts on the frame after its loading screen first
    // shows: building the server generates the spawn area and takes a while.
    std::optional<SessionPlan> pendingPlan;
    u32 pendingFrames = 0; // frames drawn since: start once the loading screen has been on screen
    auto begin = [&](const SessionPlan& plan) {
        if (plan.showLoading && !pendingPlan && menus.screen() != game::MenuScreen::Loading) {
            pendingPlan = plan;
            pendingFrames = 0;
            menus.showLoading(plan.connect.empty() ? "Growing the world" : "Joining the server");
            return true;
        }
        pendingPlan.reset();
        std::string error;
        session = startSession(plan, blocks, *renderer, jobs, gameContent, uiSounds, error);
        if (!session) {
            DC_LOG_ERROR("{}", error);
            menus.showMessage("Oh no", error);
            return false;
        }
        if (args.timeOfDay >= 0.0f && session->server) {
            std::unique_lock<std::mutex> hold;
            if (session->serverThread)
                hold = session->serverThread->lock();
            session->server->sim().setTimeOfDay(args.timeOfDay);
        }
        resetHud(session->players());
        if (plan.showLoading)
            menus.showLoading(plan.connect.empty() ? "Growing the world" : "Joining the server");
        else
            menus.close();
        return true;
    };

    if (startOnMenu) {
        menus.showTitle();
    } else {
        menus.close();
        if (!begin(planFromArgs()))
            return EXIT_FAILURE;
    }

    game::Autopilot autopilot;
    std::unique_ptr<game::AgentInput> agentInput;
    if (useAgent && session)
        agentInput = std::make_unique<game::AgentInput>(blocks, args.agentScript, args.agentLog);
    std::vector<render::View> hudViews;
    std::vector<platform::InputSnapshot> inputs;
    std::vector<render::UiQuad> uiQuads, menuQuads;
    f64 gameTime = 0.0;
    bool quit = false;

    Stopwatch frameTimer;
    for (u64 frame = 0; !quit && (args.frames == 0 || frame < args.frames); ++frame) {
        f64 dt = frameTimer.elapsedSeconds();
        frameTimer.reset();
        if (args.fixedDt || frame == 0)
            dt = 1.0 / 60.0;
        dt = std::min(dt, 0.25); // a debugger pause is not a quarter hour of physics
        gameTime += dt;
        const f32 fdt = static_cast<f32>(dt);

        const platform::FrameEvents ev = window->pollEvents();
        if (ev.quitRequested)
            break;
        if (ev.resized)
            renderer->resize(ev.framebufferWidth, ev.framebufferHeight);
        const uvec2 fb = window->framebufferSize();
        const std::span<const platform::InputSnapshot> raw = window->inputs();

        // ---- menus (title, pause, settings, ...) ----
        const bool inGame = session && !session->loading;
        if (interactive && inGame && !menus.isOpen() && ev.focusLost && !session->online)
            menus.showPause(false); // alt-tab pauses a single-player game
        menuQuads.clear();
        if (menus.isOpen()) {
            window->setTextInput(menus.typing());
            const game::MenuInput mi =
                menuInput.read(raw, window->textInput(), window->lastPressedControl(), menus.typing(), fdt);
            const game::MenuRequest req = menus.update(mi, fb, fdt, inGame, menuQuads);
            menus.ui().takeSounds(uiSounds);
            using Kind = game::MenuRequest::Kind;
            switch (req.kind) {
            case Kind::None:
                break;
            case Kind::Quit:
                quit = true;
                break;
            case Kind::Resume:
                menus.close();
                break;
            case Kind::SaveAndQuit:
                endSession();
                menus.showTitle();
                break;
            case Kind::CreateWorld:
                if (game::writeWorldOptions(req.worldDir, req.options))
                    begin(planFromMenu(req));
                else
                    menus.showMessage("Oh no", "Could not create the world folder.");
                break;
            case Kind::PlayWorld:
            case Kind::JoinServer:
                begin(planFromMenu(req));
                break;
            }
            if (menus.takeSettingsChanged()) {
                applySettings();
                applyVolumes();
                if (session)
                    resetHud(session->players());
            }
        } else {
            // Writing on a sign takes typed text too.
            window->setTextInput(session && ((session->signUi && session->signUi->keyboardTyping()) ||
                                             (session->chatUi && session->chatUi->keyboardTyping()) ||
                                             (session->inventoryUi && session->inventoryUi->keyboardTyping())));
        }

        if (pendingPlan && pendingFrames >= 2) {
            const SessionPlan plan = *pendingPlan;
            pendingPlan.reset();
            begin(plan);
        }

        // ---- music: the zone follows where the player is (music_zone.hpp) ----
        {
            game::MusicZoneInput mz;
            mz.inWorld = session && !session->loading;
            sound->setMusicZone(game::musicZone(mz));
            sound->update(fdt);
        }

        // ---- the game ----
        std::span<const render::View> views;
        if (session) {
            Session& s = *session;
            inputs.assign(raw.begin(), raw.end());
            inputs.resize(s.players());
            const bool menuUp = menus.isOpen();
            u32 mousePlayer = ~0u; // the local player on keyboard and mouse, if any
            for (u32 i = 0; i < s.players(); ++i) {
                platform::InputSnapshot& in = inputs[i];
                if (agentInput && i == 0) {
                    in = agentInput->input(s.server ? &s.server->sim() : nullptr, s.localPlayer(0), fdt);
                    continue;
                }
                if (args.autopilot) {
                    in = autopilot.input(i, gameTime, fdt);
                    continue;
                }
                if (menuUp) { // the menu has the input; the players stand still
                    platform::InputSnapshot idle;
                    idle.connected = in.connected;
                    idle.device = in.device;
                    in = idle;
                    continue;
                }
                if (in.wasPressed(platform::Action::ToggleDebugOverlay) && i < hudModes.size())
                    hudModes[i] = static_cast<HudMode>((static_cast<u8>(hudModes[i]) + 1) % 3);
                if (in.device == platform::DeviceKind::KeyboardMouse && interactive)
                    mousePlayer = i;
                // The chat line takes everything while it is open (Esc closes it, Enter sends).
                if (s.chatUi && !(s.signUi && s.signUi->isOpen(i)) && !(s.inventoryUi && s.inventoryUi->isOpen(i))) {
                    const bool keys = in.device == platform::DeviceKind::KeyboardMouse;
                    const bool wasOpen = s.chatUi->isOpen(i);
                    s.chatUi->handleInput(i, in, keys ? window->textInput() : std::string_view{},
                                          keys ? window->lastPressedControl() : platform::Control{});
                    if (wasOpen || s.chatUi->isOpen(i))
                        continue;
                }
                if (s.signUi) { // the sign editor takes everything while it is open (Esc closes it)
                    const bool keys = in.device == platform::DeviceKind::KeyboardMouse;
                    s.signUi->handleInput(i, in, keys ? window->textInput() : std::string_view{},
                                          keys ? window->lastPressedControl() : platform::Control{}, fdt);
                    if (s.signUi->isOpen(i))
                        continue;
                }
                if (s.inventoryUi && s.inventoryUi->isOpen(i))
                    continue; // the inventory screen uses its own keys (Esc closes it)
                if (s.progressUi) { // advancements and statistics (L); Esc closes it
                    const bool wasOpen = s.progressUi->isOpen(i);
                    s.progressUi->handleInput(i, in);
                    if (wasOpen || s.progressUi->isOpen(i))
                        continue;
                }
                if (interactive && in.wasPressed(platform::Action::Pause)) {
                    menus.showPause(s.online);
                    in.pressed.reset();
                }
            }
            if (s.inventoryUi && !menuUp)
                for (u32 i = 0; i < s.players(); ++i)
                    if (!(s.signUi && s.signUi->isOpen(i)))
                        s.inventoryUi->handleInput(i, inputs[i], fdt,
                                                   inputs[i].device == platform::DeviceKind::KeyboardMouse
                                                       ? window->textInput()
                                                       : std::string_view{});

            // Mouse: captured for looking around, free for menus and the inventory screen.
            if (interactive) {
                const bool inventoryOpen =
                    s.inventoryUi && mousePlayer < s.players() && s.inventoryUi->isOpen(mousePlayer);
                const bool signOpen = s.signUi && mousePlayer < s.players() && s.signUi->isOpen(mousePlayer);
                const bool wantCaptured = !menus.isOpen() && !inventoryOpen && !signOpen;
                if (window->isMouseCaptured() != wantCaptured)
                    window->setMouseCaptured(wantCaptured);
            }

            // A single-player game waits while the pause menu or settings are up.
            const bool paused = menus.isOpen() && !s.online && !s.loading;
            const f64 simDt = paused ? 0.0 : dt;
            if (s.serverThread) {
                s.serverThread->setPaused(paused); // it ticks, watches and autosaves on its own
            } else if (s.server) {
                s.server->update(simDt);
                if (s.discoveries)
                    s.discoveries->update(s.server->sim(), static_cast<f32>(simDt));
                s.sinceSave += simDt;
                if (s.sinceSave >= kAutosaveSeconds) {
                    s.sinceSave = 0.0;
                    s.saveWorld();
                }
            }

            const f32 aspect = fb.y > 0 ? static_cast<f32>(fb.x) / static_cast<f32>(fb.y) : 1.0f;
            exploreHud.scaleLook(inputs); // a raised spyglass slows looking around
            views = s.client->frame(static_cast<f32>(simDt), inputs, aspect);
            if (s.client->state() == client::ClientState::Disconnected && !s.server) {
                DC_LOG_ERROR("lost the connection to the server");
                if (!startOnMenu)
                    break;
                endSession();
                menus.showMessage("Disconnected", "Lost the connection to the server.");
                views = {};
            }
            if (session && session->loading) {
                session->loadingSeconds += fdt;
                const bool ready = session->client->state() == client::ClientState::Connected &&
                                   session->loadingSeconds > 0.75f &&
                                   (renderer->stats().chunksResident >= 200 || renderer->isNull());
                if (ready || session->loadingSeconds > 20.0f) {
                    session->loading = false;
                    menus.close();
                }
            }
            // ---- sound effects: where each player hears from, then what happened ----
            if (session) {
                listeners.clear();
                for (const client::Client::Ear& ear : session->client->ears())
                    listeners.push_back({ear.position, ear.forward});
                sound->setListeners(listeners);
                const u32 localPlayers = session->players();
                for (const client::SoundEvent& e : session->client->soundEvents())
                    sound->playSound(game::toRequest(
                        e, game::soundName(e, materials, archetypes, soundNameBuffer), localPlayers));
                const u32 screens = std::min<u32>(localPlayers, platform::kMaxLocalPlayers);
                for (u32 i = 0; i < screens; ++i)
                    screenOpen[i] = (session->inventoryUi && session->inventoryUi->isOpen(i)) ||
                                    (session->signUi && session->signUi->isOpen(i));
                screenSounds.update(std::span<const bool>(screenOpen.data(), screens), uiSounds);
            }
        } else if (interactive && window->isMouseCaptured()) {
            window->setMouseCaptured(false);
        }
        if (!session)
            sound->setListeners({}); // menus only: nothing in the world is heard
        // UI cues from the menus and the inventory: not in the world.
        for (const game::UiSound u : uiSounds) {
            audio::SoundRequest r;
            r.name = game::uiSoundName(u);
            sound->playSound(r);
        }
        uiSounds.clear();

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
        applyFov(hudViews, settings.fovDegrees);
        explorePlayers.clear();
        if (session && session->content && !session->loading) {
            for (u32 i = 0; i < hudViews.size() && i < session->players(); ++i) {
                game::ExplorePlayer e;
                e.tool = game::heldExploreTool(*session->content, session->client->inventory(i),
                                               session->client->selectedSlot(i));
                e.view = &hudViews[i];
                e.status = session->client->status(i);
                if (i < inputs.size()) {
                    e.usePressed = inputs[i].wasPressed(platform::Action::Place);
                    e.useDown = inputs[i].isDown(platform::Action::Place);
                }
                e.hidden = menus.isOpen() || (session->inventoryUi && session->inventoryUi->isOpen(i)) ||
                           (session->signUi && session->signUi->isOpen(i));
                explorePlayers.push_back(e);
            }
        }
        exploreHud.update(fdt, explorePlayers);
        exploreHud.applyZoom(hudViews);
        if (session && !menus.isOpen()) {
            for (u32 i = 0; i < hudViews.size() && i < hudModes.size(); ++i) {
                if (hudModes[i] == HudMode::Off)
                    continue;
                std::unique_lock<std::mutex> hold;
                if (session->serverThread) { // mid-tick: keep last frame's text rather than wait
                    hold = session->serverThread->tryLock();
                    if (!hold.owns_lock())
                        continue;
                }
                const sim::PlayerInfo* p = session->localPlayer(i);
                hudViews[i].hudText = game::hudFor(hudViews[i], session->server ? &session->server->sim() : nullptr, p,
                                                   blocks, agentInput && i == 0 ? &agentInput->agent() : nullptr,
                                                   hudModes[i] == HudMode::Detailed);
            }
        } else {
            for (render::View& v : hudViews)
                v.drawCrosshair = false;
        }
        uiQuads.clear();
        if (session && session->inventoryUi && !session->loading) {
            statuses.clear();
            armorPoints.clear();
            for (u32 i = 0; i < session->players(); ++i) {
                statuses.push_back(session->client->status(i));
                hiddenFlags[i] = session->inventoryUi->isOpen(i) || (session->signUi && session->signUi->isOpen(i));
                armorPoints.push_back(session->content ? game::wornArmorPoints(*session->content,
                                                                               session->client->inventory(i))
                                                       : 0u);
            }
            exploreHud.build(fb, explorePlayers, session->client->map(), mapPalette, uiQuads);
            combatHud.build(fb, fdt, statuses,
                            std::span<const bool>(hiddenFlags.data(), session->players()),
                            uiQuads, armorPoints);
            session->inventoryUi->build(fb, fdt, uiQuads);
        }
        if (session && session->signUi && !session->loading && !menus.isOpen())
            session->signUi->build(fb, fdt, uiQuads);
        if (session && session->progressUi && !session->loading) {
            session->progressUi->update(menus.isOpen() ? 0.0f : fdt);
            if (!menus.isOpen())
                session->progressUi->build(fb, uiQuads);
        }
        if (session && session->chatUi && !session->loading) {
            session->chatUi->update(menus.isOpen() ? 0.0f : fdt);
            if (!menus.isOpen())
                session->chatUi->build(fb, uiQuads);
        }
        uiQuads.insert(uiQuads.end(), menuQuads.begin(), menuQuads.end());
        renderer->setUiQuads(uiQuads);
        if (!session) { // nothing of a world to draw behind the menus
            renderer->setEntityBoxes({});
            renderer->setModelInstances({});
        }
        renderer->render(hudViews);
        if (pendingPlan)
            ++pendingFrames;

        tools::FrameStats stats = tools::latestFrameStats();
        stats.frameMs = static_cast<f32>(dt * 1000.0);
        tools::publishFrameStats(stats);
        DC_PROFILE_PLOT("frame ms", dt * 1000.0);

        tools::drawOverlay();
        DC_PROFILE_FRAME();
    }
    tools::unregisterPanel(jobsPanel);
    agentInput.reset();
    endSession();
    saveSettings(settings, settingsFile);

    DC_LOG_INFO("client exiting cleanly");
    return EXIT_SUCCESS;
}
