// End-to-end client tests (WS7): an in-process authoritative server over
// loopback, the real Client, and a renderer that records what it is given.
// Covers chunk streaming into meshes, predicted movement that agrees with the
// server, click to break and place (visible the same frame), split screen and
// rollback of an edit the server rejects.

#include <set>
#include "dc/world/shapes.hpp"
#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <thread>
#include <unordered_map>

#include "dc/client/client.hpp"
#include "dc/core/jobs.hpp"
#include "dc/net/transport.hpp"
#include "dc/render/renderer.hpp"
#include "dc/sim/server.hpp"
#include "net_test_client.hpp"

using namespace dc;

namespace {

class RecordingRenderer final : public render::Renderer {
public:
    bool loadBlockTextures(std::span<const std::string>, const std::filesystem::path&) override { return true; }
    void upload(world::ChunkCoord c, const meshing::MeshData& mesh) override {
        ++uploads;
        if (mesh.empty())
            meshes.erase(c);
        else
            meshes[c] = mesh.quadCount();
    }
    void remove(world::ChunkCoord c) override { meshes.erase(c); }
    void setEntityBoxes(std::span<const render::EntityBox> boxes) override { entityBoxes.assign(boxes.begin(), boxes.end()); }
    render::ModelId addModel(const render::ModelMesh& mesh) override {
        modelVertices.push_back(static_cast<u32>(mesh.vertices.size()));
        return static_cast<render::ModelId>(modelVertices.size());
    }
    void setModelInstances(std::span<const render::ModelInstance> instances) override {
        modelInstances.assign(instances.begin(), instances.end());
    }
    void render(std::span<const render::View>) override {}
    void resize(u32, u32) override {}
    render::RenderStats stats() const override { return {}; }
    void setClimateTint(const render::ClimateTint&) override {}
    bool isNull() const override { return false; }

    u64 uploads = 0;
    std::vector<render::EntityBox> entityBoxes; // last frame's
    std::vector<u32> modelVertices;              // per added model
    std::vector<render::ModelInstance> modelInstances; // last frame's
    std::unordered_map<world::ChunkCoord, u32, world::ChunkCoordHash> meshes; // coord -> quads
};

constexpr f32 kDt = 1.0f / 60.0f;

struct Game {
    world::BlockRegistry registry;
    world::CoreBlocks blocks = world::registerCoreBlocks(registry);
    net::LoopbackNetwork network;
    std::unique_ptr<sim::Server> server;
    RecordingRenderer renderer;
    JobSystem jobs;
    std::unique_ptr<client::Client> client;
    std::vector<platform::InputSnapshot> inputs;

    world::BlockId sign = world::kInvalidBlock;
    std::shared_ptr<const items::Content> content;

    explicit Game(u32 players, std::filesystem::path avatar = {}, bool thirdPerson = false,
                  std::filesystem::path figures = {}, bool withSign = false,
                  std::string_view contentText = {}) {
        if (withSign) { // last in the registry, so the last hotbar entry
            world::BlockDesc d = world::BlockDesc::uniform("test_sign", "stone");
            d.shape = world::BlockShape::Sign;
            sign = world::addShapedFamily(registry, d);
        }
        sim::ServerConfig sc;
        sc.sim.viewRadiusChunks = 2;
        sc.sim.generator.seaLevel = -1; // flat, cave-free: top block at y = -1, spawn at y = 0
        sc.sim.generator.surfaceAmplitude = 0;
        sc.sim.generator.caveDensity = 0.0f;
        sc.sim.spawnCreatures = false; // tests spawn the creatures they need
        if (!contentText.empty()) {
            auto c = std::make_shared<items::Content>();
            EXPECT_TRUE(items::loadContent(contentText, registry, *c).ok());
            content = c;
            sc.sim.content = content;
        }
        server = std::make_unique<sim::Server>(registry, sc, network.createServer());
        client::ClientConfig cc;
        cc.localPlayerNames.clear();
        for (u32 i = 0; i < players; ++i)
            cc.localPlayerNames.push_back("P" + std::to_string(i + 1));
        cc.avatarModel = avatar;
        cc.startInThirdPerson = thirdPerson;
        cc.figureModels = figures;
        client = std::make_unique<client::Client>(
            client::ClientDeps{&registry, &renderer, &jobs, network.connectClient(), content.get()}, cc);
        inputs.resize(players);
        for (auto& in : inputs) {
            in.connected = true;
            in.device = platform::DeviceKind::KeyboardMouse;
        }
    }

    std::vector<render::View> frame() {
        server->update(kDt);
        network.advanceTime(kDt);
        auto v = client->frame(kDt, inputs, 16.0f / 9.0f);
        for (auto& in : inputs) { // one-frame inputs
            in.look = vec2(0.0f);
            in.pressed.reset();
        }
        return {v.begin(), v.end()};
    }
    std::vector<render::View> run(int frames) {
        std::vector<render::View> v;
        for (int i = 0; i < frames; ++i)
            v = frame();
        return v;
    }
    // Runs frames until mesh jobs stop uploading (30 quiet frames in a row), so
    // a test that reads meshes doesn't race the job threads under load.
    void settleMeshes() {
        u64 last = renderer.uploads;
        int quiet = 0;
        for (int i = 0; i < 3000 && quiet < 30; ++i) {
            frame();
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            quiet = renderer.uploads == last ? quiet + 1 : 0;
            last = renderer.uploads;
        }
    }
    const sim::PlayerInfo& serverPlayer(usize i) const { return server->sim().players()[i]; }
    void press(u32 player, platform::Action a) {
        inputs[player].pressed.set(static_cast<usize>(a));
        inputs[player].down.set(static_cast<usize>(a));
    }
    // Let go (holding Place keeps placing blocks, as in Minecraft).
    void release(u32 player, platform::Action a) { inputs[player].down.reset(static_cast<usize>(a)); }
};

} // namespace

TEST(ClientGame, StreamsChunksIntoMeshesAndStandsOnGround) {
    Game g(1);
    const auto views = g.run(120); // 2 s
    EXPECT_EQ(g.client->state(), client::ClientState::Connected);
    EXPECT_GT(g.renderer.meshes.size(), 5u);
    EXPECT_TRUE(g.renderer.meshes.contains(world::ChunkCoord(0, -1, 0))); // the ground under spawn
    ASSERT_EQ(views.size(), 1u);
    EXPECT_NEAR(views[0].position.y, 1.62f, 0.02f); // eyes above feet at y = 0
    EXPECT_FLOAT_EQ(views[0].viewDistance, client::ClientConfig{}.viewDistanceSingle);
}

TEST(ClientGame, PredictedWalkingAgreesWithServer) {
    Game g(1);
    g.run(60);
    g.inputs[0].move = {0.0f, 1.0f};
    g.run(60); // walk forward (-Z) for 1 s
    g.inputs[0].move = {0.0f, 0.0f};
    const auto views = g.run(30); // stop and let the server catch up
    const vec3 server = g.serverPlayer(0).move.position;
    EXPECT_LT(server.z, -2.0f);
    EXPECT_NEAR(views[0].position.x, server.x, 0.05f);
    EXPECT_NEAR(views[0].position.z, server.z, 0.05f);
}

TEST(ClientGame, BreakAndPlaceShowTheSameFrameAndReachTheServer) {
    Game g(1);
    g.run(60);
    g.inputs[0].look = {0.0f, -1.2f}; // look down at the ground in front
    g.run(1);
    g.settleMeshes(); // every chunk meshed: no job result can land after the click's mesh
    auto views = g.frame();
    ASSERT_TRUE(views[0].hasHighlight);
    const ivec3 target = views[0].highlightVoxel;
    EXPECT_EQ(target.y, -1);
    const world::ChunkCoord chunk = world::chunkOf(target);
    ASSERT_TRUE(g.renderer.meshes.contains(chunk));
    const u32 quadsBefore = g.renderer.meshes.at(chunk);

    // Break: the chunk is re-meshed in the frame of the click.
    g.press(0, platform::Action::Break);
    const u64 uploadsBefore = g.renderer.uploads;
    g.frame();
    EXPECT_GT(g.renderer.uploads, uploadsBefore);
    EXPECT_NE(g.renderer.meshes.at(chunk), quadsBefore); // the hole has walls
    g.run(10);
    EXPECT_EQ(g.server->sim().world().getBlock(target), world::kAir);

    // Place into the hole again: aim at the block below it, top face.
    views = g.frame();
    ASSERT_TRUE(views[0].hasHighlight);
    const ivec3 below = views[0].highlightVoxel;
    EXPECT_EQ(below, target - ivec3(0, 1, 0));
    g.press(0, platform::Action::Place);
    g.frame();
    g.release(0, platform::Action::Place);
    g.run(10);
    EXPECT_NE(g.server->sim().world().getBlock(target), world::kAir);
    // The client's copy matches the server after confirmation (no rollback).
    g.run(60);
    EXPECT_NE(g.server->sim().world().getBlock(target), world::kAir);
    views = g.frame();
    EXPECT_EQ(views[0].highlightVoxel, target);
}

TEST(ClientGame, PlacingOrUsingASignOpensItsEditor) {
    Game g(1, {}, false, {}, true);
    g.run(60);
    EXPECT_FALSE(g.client->takeSignEdit(0));
    g.press(0, platform::Action::PrevItem); // wraps to the last hotbar entry: the sign
    g.inputs[0].look = {0.0f, -1.2f};
    g.run(2);
    auto views = g.frame();
    ASSERT_TRUE(views[0].hasHighlight);
    const ivec3 at = views[0].highlightVoxel + ivec3(0, 1, 0);
    g.press(0, platform::Action::Place);
    g.frame();
    const auto edit = g.client->takeSignEdit(0);
    ASSERT_TRUE(edit);
    EXPECT_EQ(edit->voxel, at);
    EXPECT_FALSE(g.client->takeSignEdit(0)); // once
    g.client->requestSignText(0, at, {"Hello", "", "", ""});
    g.run(10);
    ASSERT_NE(g.server->sim().signs().find(at), nullptr);
    EXPECT_EQ((*g.server->sim().signs().find(at))[0], "Hello");

    // Using it again (aiming at the sign) reopens it with its text instead of placing.
    views = g.frame();
    ASSERT_EQ(views[0].highlightVoxel, at);
    g.press(0, platform::Action::Place);
    g.frame();
    const auto again = g.client->takeSignEdit(0);
    ASSERT_TRUE(again);
    EXPECT_EQ(again->lines[0], "Hello");
    EXPECT_EQ(g.server->sim().world().getBlock(at + ivec3(0, 1, 0)), world::kAir);
}

TEST(ClientGame, SplitScreenGivesEachPlayerAViewAndAServerPlayer) {
    Game g(4);
    const auto views = g.run(90);
    ASSERT_EQ(views.size(), 4u);
    EXPECT_EQ(g.server->sim().players().size(), 4u);
    for (const render::View& v : views) {
        EXPECT_FLOAT_EQ(v.viewport.width, 0.5f);
        EXPECT_FLOAT_EQ(v.viewport.height, 0.5f);
        EXPECT_NEAR(v.position.y, 1.62f, 0.02f);
        EXPECT_FLOAT_EQ(v.viewDistance, client::ClientConfig{}.viewDistanceSplitScreen);
    }
    // Player 2 walks; player 1 stays put.
    g.inputs[1].move = {0.0f, 1.0f};
    const auto after = g.run(60);
    EXPECT_NEAR(after[0].position.z, views[0].position.z, 0.01f);
    EXPECT_LT(after[1].position.z, views[1].position.z - 2.0f);
}

// The server rejects a predicted edit: another client digs out the block we
// place onto before our command arrives (100 ms latency each way). The client
// shows the block at once, then rolls it back when the server never confirms it.
TEST(ClientGame, RejectedEditRollsBack) {
    Game g(1);
    g.network.setConditions({.latencyMs = 100.0f});
    test::NetTestClient bot(g.registry, g.network.connectClient(), {"Bot"});
    auto both = [&](int frames) {
        std::vector<render::View> v;
        for (int i = 0; i < frames; ++i) {
            bot.pump();
            bot.tick();
            v = g.frame();
            bot.pump();
        }
        return v;
    };
    both(120);
    ASSERT_TRUE(bot.welcomed());
    g.inputs[0].look = {0.0f, -1.2f};
    auto views = both(2);
    ASSERT_TRUE(views[0].hasHighlight);
    const ivec3 ground = views[0].highlightVoxel;
    const ivec3 above = ground + ivec3(0, 1, 0);

    bot.pump();
    bot.tick({net::EditKind::Break, ground, {0, 1, 0}, world::kAir}); // reaches the server first
    both(2);
    g.press(0, platform::Action::Place);
    both(1);
    g.release(0, platform::Action::Place);
    views = both(1);
    EXPECT_EQ(views[0].highlightVoxel, above); // predicted: we now look at the new block

    both(150); // ack + rollback timeout
    EXPECT_EQ(g.server->sim().world().getBlock(above), world::kAir);
    EXPECT_EQ(g.server->sim().world().getBlock(ground), world::kAir);
    views = both(1);
    EXPECT_NE(views[0].highlightVoxel, above); // rolled back
    EXPECT_NE(views[0].highlightVoxel, ground); // and the bot's dig arrived
}

TEST(ClientGame, StationNearLooksAroundTheEyeInTheClientWorld) {
    Game g(1);
    EXPECT_FALSE(g.client->stationNear(0, g.blocks.stone)) << "no world yet";
    g.run(120);
    // Flat ground right under the feet (eye 1.62 m up); hell rock is far below.
    const world::BlockId ground = g.server->sim().world().getBlock({0, -1, 0});
    ASSERT_NE(ground, world::kAir);
    EXPECT_TRUE(g.client->stationNear(0, ground));
    EXPECT_FALSE(g.client->stationNear(0, g.blocks.hellrock));
    EXPECT_FALSE(g.client->stationNear(0, ground, 0.5f)) << "out of a short reach";
    EXPECT_FALSE(g.client->stationNear(0, world::kInvalidBlock));
    EXPECT_FALSE(g.client->stationNear(3, ground)) << "no such local player";
}

TEST(ClientGame, UsingACraftingStationOpensItsRecipes) {
    // Whatever the flat ground is made of is a "workbench" here.
    Game g(1, {}, false, {}, false,
           "[recipe a]\nin = dirt\nout = sand\nstation = grass\n"
           "[recipe b]\nin = dirt\nout = grass\nstation = sand\n");
    g.run(120);
    g.inputs[0].look = {0.0f, -1.2f};
    auto views = g.run(2);
    ASSERT_TRUE(views[0].hasHighlight);
    const ivec3 target = views[0].highlightVoxel;
    const world::BlockId ground = g.server->sim().world().getBlock(target);
    EXPECT_FALSE(g.client->takeStationUse(0));
    g.press(0, platform::Action::Place);
    g.run(2);
    const std::optional<world::BlockId> used = g.client->takeStationUse(0);
    ASSERT_TRUE(used);
    EXPECT_EQ(*used, ground);
    EXPECT_FALSE(g.client->takeStationUse(0)) << "once";
    EXPECT_EQ(g.server->sim().world().getBlock(target + ivec3(0, 1, 0)), world::kAir) << "nothing placed on it";
    // Crouching places against it instead of opening it.
    g.inputs[0].down.set(static_cast<usize>(platform::Action::Crouch));
    g.press(0, platform::Action::Place);
    g.run(2);
    EXPECT_FALSE(g.client->takeStationUse(0));
    EXPECT_FALSE(g.client->takeStationUse(5));
}

TEST(ClientGame, DrawsCreaturesButNotLocalPlayers) {
    Game g(2);
    g.run(60);
    EXPECT_TRUE(g.renderer.entityBoxes.empty()) << "split-screen players must not draw themselves";
    creatures::CreatureSystem& cs = g.server->sim().creatureSystem();
    cs.clear();
    const creatures::ArchetypeId fawn = *cs.catalog().find("fawn");
    const net::EntityId id = cs.spawn(fawn, vec3(4.5f, 0.0f, 4.5f));
    ASSERT_NE(id, net::kInvalidEntity);
    g.run(10);
    const usize parts = cs.catalog().get(fawn).model.parts.size();
    ASSERT_GE(g.renderer.entityBoxes.size(), parts);
    // The boxes are near the creature.
    const vec3 pos = cs.info(id)->state.position;
    for (const render::EntityBox& b : g.renderer.entityBoxes)
        EXPECT_LT(glm::distance(b.center, pos), 3.0f);
    cs.despawn(id);
    g.run(10);
    EXPECT_TRUE(g.renderer.entityBoxes.empty());
}

TEST(ClientGame, TownsfolkAndAnimalsAreDrawnAsModels) {
    Game g(1, {}, false, DC_TOWNSFOLK_DIR);
    g.run(30);
    ASSERT_EQ(g.renderer.modelVertices.size(), 31u)
        << "fifteen townsfolk and sixteen animals and monsters are uploaded once";
    creatures::CreatureSystem& cs = g.server->sim().creatureSystem();
    cs.clear();
    const creatures::Catalog& cat = cs.catalog();
    const net::EntityId smith = cs.spawn(*cat.find("villager"), vec3(4.5f, 0.0f, 4.5f), 8);
    const net::EntityId guard = cs.spawn(*cat.find("villager"), vec3(-4.5f, 0.0f, 4.5f), 3);
    const net::EntityId hen = cs.spawn(*cat.find("chicken"), vec3(3.5f, 0.0f, -3.5f), 2);
    const net::EntityId fawn = cs.spawn(*cat.find("fawn"), vec3(-3.5f, 0.0f, -3.5f));
    const net::EntityId rabbit = cs.spawn(*cat.find("rabbit"), vec3(0.5f, 0.0f, 6.5f));
    const net::EntityId hedgehog = cs.spawn(*cat.find("hedgehog"), vec3(-0.5f, 0.0f, -6.5f));
    const net::EntityId angler = cs.spawn(*cat.find("anglerfish"), vec3(6.5f, 0.0f, 0.5f));
    ASSERT_NE(fawn, net::kInvalidEntity);
    ASSERT_NE(rabbit, net::kInvalidEntity);
    ASSERT_NE(hedgehog, net::kInvalidEntity);
    ASSERT_NE(angler, net::kInvalidEntity);
    g.run(10);
    ASSERT_EQ(g.renderer.modelInstances.size(), 6u);
    std::set<render::ModelId> models;
    for (const net::EntityId id : {smith, guard, hen, fawn, rabbit, hedgehog}) {
        const vec3 pos = cs.info(id)->state.position;
        bool found = false;
        for (const render::ModelInstance& m : g.renderer.modelInstances) {
            if (glm::distance(m.position, pos) < 0.5f) {
                found = true;
                models.insert(m.model);
                EXPECT_EQ(m.hiddenInViews, 0u);
            }
        }
        EXPECT_TRUE(found) << "entity " << id;
    }
    EXPECT_EQ(models.size(), 6u) << "smith, guard, chicken, deer, rabbit and hedgehog are different models";
    // The anglerfish has no model yet: it stays boxes, and only it.
    const usize parts = cat.get(*cat.find("anglerfish")).model.parts.size();
    EXPECT_EQ(g.renderer.entityBoxes.size(), parts);
}

TEST(ClientGame, CreaturesStayBoxesWithoutFigureModels) {
    Game g(1, {}, false, "no/such/folder");
    g.run(10);
    EXPECT_TRUE(g.renderer.modelVertices.empty());
    creatures::CreatureSystem& cs = g.server->sim().creatureSystem();
    cs.clear();
    cs.spawn(*cs.catalog().find("villager"), vec3(4.5f, 0.0f, 4.5f), 1);
    g.run(10);
    EXPECT_TRUE(g.renderer.modelInstances.empty());
    EXPECT_FALSE(g.renderer.entityBoxes.empty());
}

TEST(ClientGame, AvatarModelDrawsSplitScreenPlayersButHidesYourOwnBody) {
    Game g(2, DC_AVATAR_GLB);
    g.run(30);
    g.inputs[1].move = vec2(0.0f, 1.0f); // player 2 walks off the shared spawn point
    g.run(20);
    g.inputs[1].move = vec2(0.0f);
    g.run(30);
    ASSERT_EQ(g.renderer.modelVertices.size(), 1u) << "the avatar model is uploaded once";
    EXPECT_EQ(g.renderer.modelVertices[0], 10660u);
    EXPECT_TRUE(g.renderer.entityBoxes.empty()) << "players are models now, not boxes";
    ASSERT_EQ(g.renderer.modelInstances.size(), 2u);
    // Player i is hidden in view i only, so each sees the other.
    EXPECT_EQ(g.renderer.modelInstances[0].hiddenInViews, 0b01u);
    EXPECT_EQ(g.renderer.modelInstances[1].hiddenInViews, 0b10u);
    for (usize i = 0; i < 2; ++i) {
        EXPECT_EQ(g.renderer.modelInstances[i].model, 1u);
        const vec3 feet = g.serverPlayer(i).move.position;
        EXPECT_LT(glm::distance(g.renderer.modelInstances[i].position, feet), 0.3f);
    }
}

TEST(ClientGame, ThirdPersonToggleMovesTheCameraBehindTheAvatar) {
    Game g(1, DC_AVATAR_GLB);
    const auto first = g.run(60);
    ASSERT_EQ(g.renderer.modelInstances.size(), 1u);
    EXPECT_EQ(g.renderer.modelInstances[0].hiddenInViews, 1u);
    g.press(0, platform::Action::ToggleCamera);
    const auto third = g.frame();
    EXPECT_EQ(g.renderer.modelInstances[0].hiddenInViews, 0u) << "you can see yourself in third person";
    // The camera moved back (yaw 0 looks down -Z, so back is +Z) and stays at eye height or so.
    const vec3 d = third[0].position - first[0].position;
    EXPECT_GT(d.z, 2.0f);
    EXPECT_LT(std::abs(d.x), 0.2f);
    g.press(0, platform::Action::ToggleCamera);
    const auto back = g.frame();
    EXPECT_LT(glm::distance(back[0].position, first[0].position), 0.05f);
    EXPECT_EQ(g.renderer.modelInstances[0].hiddenInViews, 1u);
}

TEST(ClientGame, ThirdPersonCameraStopsAtTheGround) {
    Game g(1, DC_AVATAR_GLB, true);
    g.run(60);
    // Look almost straight up: the camera swings down behind the player into
    // the ground (top block at y = -1, so its surface is y = 0) and must stop above it.
    g.inputs[0].look = vec2(0.0f, 1.45f);
    const auto views = g.run(5);
    const vec3 feet = g.serverPlayer(0).move.position;
    EXPECT_GT(views[0].position.y, 0.05f) << "camera above the ground";
    EXPECT_LT(glm::distance(views[0].position, feet + vec3(0, 1.62f, 0)), 3.0f) << "pulled in from 3.5 m";
}

TEST(ClientGame, OnlinePlayersSeeEachOthersAvatars) {
    Game g(1, DC_AVATAR_GLB);
    RecordingRenderer otherRenderer;
    client::ClientConfig cc;
    cc.localPlayerNames = {"Friend"};
    cc.avatarModel = DC_AVATAR_GLB;
    client::Client other({&g.registry, &otherRenderer, &g.jobs, g.network.connectClient()}, cc);
    std::vector<platform::InputSnapshot> otherInputs(1);
    otherInputs[0].connected = true;
    for (int i = 0; i < 90; ++i) {
        otherInputs[0].move = vec2(0.0f, i >= 30 && i < 50 ? 1.0f : 0.0f); // walk off the spawn point
        g.frame();
        other.frame(kDt, otherInputs, 16.0f / 9.0f);
    }
    // Each client: its own player (hidden in its own view) plus the other one.
    for (const RecordingRenderer* r : {&g.renderer, &otherRenderer}) {
        ASSERT_EQ(r->modelInstances.size(), 2u);
        EXPECT_EQ(r->modelInstances[0].hiddenInViews, 1u);
        EXPECT_EQ(r->modelInstances[1].hiddenInViews, 0u) << "the remote player is visible";
    }
}

TEST(ClientGame, MissingAvatarFileFallsBackToBoxes) {
    Game g(1, "no/such/model.glb");
    g.run(30);
    EXPECT_TRUE(g.renderer.modelVertices.empty());
    EXPECT_TRUE(g.renderer.modelInstances.empty());
}

TEST(ClientGame, OverlappingPlayersDoNotFillEachOthersView) {
    Game g(2, DC_AVATAR_GLB);
    g.run(60);
    // Both spawn on the same spot, so each camera is inside the other's avatar.
    ASSERT_LT(glm::distance(g.serverPlayer(0).move.position, g.serverPlayer(1).move.position), 0.3f);
    ASSERT_EQ(g.renderer.modelInstances.size(), 2u);
    EXPECT_EQ(g.renderer.modelInstances[0].hiddenInViews, 0b11u);
    EXPECT_EQ(g.renderer.modelInstances[1].hiddenInViews, 0b11u);
}

#include "entity_view.hpp"

TEST(EntityView, DroppedItemsTakeTheirBlockColour) {
    world::BlockRegistry blocks;
    const world::CoreBlocks core = world::registerCoreBlocks(blocks);
    items::Content content;
    ASSERT_TRUE(items::loadContent("", blocks, content).ok());
    const items::ItemId grassItem = content.items.itemForBlock(core.grass);
    ASSERT_NE(grassItem, items::kNoItem);

    client::EntityView view(&blocks, &content);
    net::ServerUpdate u;
    u.tick = 1;
    net::EntityState item;
    item.id = 7;
    item.kind = net::EntityKind::Item;
    item.item = grassItem;
    item.count = 3;
    u.entities.push_back(item);
    view.push(u);
    u.tick = 2;
    view.push(u);
    const auto boxes = view.build(0.5f, 30.0f, {}, {}, 100.0f);
    ASSERT_EQ(boxes.size(), 1u);
    EXPECT_EQ(boxes[0].color, client::EntityView::blockColor(blocks, core.grass));
    EXPECT_NE(boxes[0].color, client::EntityView::blockColor(blocks, world::kInvalidBlock));
}

TEST(EntityView, ExperienceOrbsGlow) {
    world::BlockRegistry blocks;
    world::registerCoreBlocks(blocks);
    items::Content content;
    ASSERT_TRUE(items::loadContent("", blocks, content).ok());
    client::EntityView view(&blocks, &content);
    net::ServerUpdate u;
    u.tick = 1;
    net::EntityState orb;
    orb.id = 9;
    orb.kind = net::EntityKind::XpOrb;
    orb.count = 12; // points
    orb.position = vec3(1.0f, 2.0f, 3.0f);
    u.entities.push_back(orb);
    view.push(u);
    u.tick = 2;
    view.push(u);
    const auto boxes = view.build(0.5f, 30.0f, {}, {}, 100.0f);
    ASSERT_EQ(boxes.size(), 2u); // the gem and its bright core
    EXPECT_GT(boxes[0].emissive, 0.0f);
    EXPECT_NEAR(boxes[0].center.x, 1.0f, 0.01f);
    EXPECT_GT(boxes[0].center.y, 2.0f); // floats a little over the ground
}

// Pillaring: look straight down, hold Place and jump. The press made while
// still standing is refused (the voxel is your own), but holding keeps
// trying, so the block goes in as soon as the jump clears it and you land on it.
TEST(ClientGame, HoldPlaceAndJumpPillarsUp) {
    Game g(1);
    g.run(60);
    g.inputs[0].look = {0.0f, -3.0f}; // straight down (pitch clamps)
    g.run(1);
    g.settleMeshes();
    const vec3 start = g.serverPlayer(0).move.position;
    const ivec3 feet(static_cast<i32>(std::floor(start.x)), static_cast<i32>(std::floor(start.y + 0.01f)),
                     static_cast<i32>(std::floor(start.z)));
    g.press(0, platform::Action::Place);
    g.frame();
    EXPECT_EQ(g.server->sim().world().getBlock(feet), world::kAir); // still standing in it
    g.inputs[0].down.set(static_cast<usize>(platform::Action::Jump));
    g.run(3);
    g.inputs[0].down.reset(static_cast<usize>(platform::Action::Jump));
    g.run(40);
    g.release(0, platform::Action::Place);
    g.run(60);
    EXPECT_NE(g.server->sim().world().getBlock(feet), world::kAir);
    EXPECT_NEAR(g.serverPlayer(0).move.position.y, static_cast<f32>(feet.y + 1), 1e-3f);
    // Exactly one block: holding on afterwards did not stack another into the player.
    EXPECT_EQ(g.server->sim().world().getBlock(feet + ivec3(0, 1, 0)), world::kAir);
}
