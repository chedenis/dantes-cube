// Signs: block families and placement, the text store and its save format,
// the wire protocol, the authoritative sim (write, break, save, reload),
// replication to clients, the editor screen, text quads and town signs.

#include "dc/meshing/mesher.hpp"
#include "dc/net/protocol.hpp"
#include "dc/net/replicator.hpp"
#include "dc/net/transport.hpp"
#include "dc/sim/server.hpp"
#include "dc/sim/sim.hpp"
#include "dc/world/shapes.hpp"
#include "dc/world/signs.hpp"

#include "blocks.hpp"
#include "item_content.hpp"
#include "net_test_client.hpp"
#include "render_internal.hpp"
#include "sign_quads.hpp"
#include "sign_ui.hpp"
#include "test_scene.hpp"
#include "towns/towns.hpp"

#include <filesystem>
#include <functional>
#include <gtest/gtest.h>
#include <numbers>
#include <utility>

using namespace dc;
using world::BlockId;
using world::Facing;
using world::SignLines;

namespace {

constexpr f32 kPi = std::numbers::pi_v<f32>;

struct TestSigns {
    world::BlockRegistry r;
    world::CoreBlocks core = world::registerCoreBlocks(r);
    BlockId sign = [this] {
        world::BlockDesc d = world::BlockDesc::uniform("test_sign", "stone");
        d.shape = world::BlockShape::Sign;
        return world::addShapedFamily(r, d);
    }();
};

// A flat world, one player at the spawn, signs registered (creative: no content).
struct SignSim : TestSigns {
    sim::SimConfig config(const std::filesystem::path& dir = {}) const {
        sim::SimConfig c;
        c.viewRadiusChunks = 2;
        c.spawnCreatures = false;
        c.generator.surfaceAmplitude = 0;
        c.generator.caveDensity = 0.0f;
        c.saveDir = dir;
        return c;
    }
    std::unique_ptr<sim::Sim> sim;
    net::PlayerId p = 0;
    i32 y = 0;
    u32 seq = 0;

    explicit SignSim(const std::filesystem::path& dir = {}) {
        sim = std::make_unique<sim::Sim>(r, config(dir));
        p = sim->addPlayer("Dante");
        y = sim->generator().surfaceHeight(0, 0);
        for (int i = 0; i < 20; ++i)
            send();
    }
    sim::TickResult send(net::EditRequest edit = {}, net::SignEditRequest text = {}, f32 yaw = 0.0f) {
        net::PlayerCommand c;
        c.player = p;
        c.sequence = ++seq;
        c.move.yaw = yaw;
        c.edit = edit;
        c.sign = text;
        return sim->tick(std::span(&c, 1));
    }
    ivec3 ground() const { return {2, y, 0}; }
};

SignLines lines(std::string a, std::string b = {}, std::string c = {}, std::string d = {}) {
    return {std::move(a), std::move(b), std::move(c), std::move(d)};
}

} // namespace

// ---- blocks -------------------------------------------------------------------

TEST(Signs, FamilyHasStandingAndWallVariants) {
    TestSigns s;
    ASSERT_NE(s.sign, world::kInvalidBlock);
    EXPECT_EQ(s.r.info(s.sign).shape, world::BlockShape::Sign);
    EXPECT_EQ(*s.r.find("test_sign_east"), world::shapedVariant(s.r, s.sign, Facing::East));
    EXPECT_EQ(*s.r.find("test_sign_wall"), world::shapedVariant(s.r, s.sign, Facing::North, true));
    EXPECT_EQ(*s.r.find("test_sign_west_wall"), world::shapedVariant(s.r, s.sign, Facing::West, true));
    EXPECT_EQ(s.r.info(*s.r.find("test_sign_west_wall")).shape, world::BlockShape::WallSign);
    for (BlockId id = s.sign; id < s.sign + 8; ++id) {
        const world::BlockInfo& info = s.r.info(id);
        EXPECT_TRUE(world::isSign(info)) << info.name;
        EXPECT_FALSE(info.solid) << info.name;
        EXPECT_FALSE(info.opaque) << info.name;
        EXPECT_EQ(info.family, s.sign) << info.name;
        const world::ShapeBoxes boxes = world::shapeBoxes(info);
        EXPECT_GT(boxes.count, 0u);
        for (u32 b = 0; b < boxes.count; ++b) {
            EXPECT_GE(glm::min(boxes.boxes[b].min.x, glm::min(boxes.boxes[b].min.y, boxes.boxes[b].min.z)), 0.0f);
            EXPECT_LE(glm::max(boxes.boxes[b].max.x, glm::max(boxes.boxes[b].max.y, boxes.boxes[b].max.z)), 1.0f);
        }
    }
    EXPECT_EQ(s.r.size(), static_cast<usize>(s.sign) + 8); // exactly eight ids
}

TEST(Signs, PlacementHangsOnWallsAndStandsFacingThePlayer) {
    TestSigns s;
    // Out of a side face: on that wall, text facing out.
    EXPECT_EQ(world::placementVariant(s.r, s.sign, 0.0f, ivec3(1, 0, 0)), world::shapedVariant(s.r, s.sign, Facing::East, true));
    EXPECT_EQ(world::placementVariant(s.r, s.sign, 1.0f, ivec3(0, 0, 1)), world::shapedVariant(s.r, s.sign, Facing::South, true));
    // On top: standing, turned toward the player (looking North -> text faces South).
    EXPECT_EQ(world::placementVariant(s.r, s.sign, 0.0f, ivec3(0, 1, 0)), world::shapedVariant(s.r, s.sign, Facing::South));
    EXPECT_EQ(world::placementVariant(s.r, s.sign, kPi * 0.5f, ivec3(0, 1, 0)), world::shapedVariant(s.r, s.sign, Facing::East));
    // Holding a variant still places from the family.
    EXPECT_EQ(world::placementVariant(s.r, *s.r.find("test_sign_east_wall"), 0.0f, ivec3(-1, 0, 0)),
              world::shapedVariant(s.r, s.sign, Facing::West, true));
}

TEST(Signs, TextFaceSitsInFrontOfTheBoard) {
    TestSigns s;
    static constexpr vec3 kOut[4] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
    for (u32 wall = 0; wall < 2; ++wall)
        for (u32 f = 0; f < 4; ++f) {
            const world::BlockInfo& info = s.r.info(world::shapedVariant(s.r, s.sign, Facing(f), wall != 0));
            const world::SignFace face = world::signFace(info);
            EXPECT_EQ(face.normal, kOut[f]) << info.name;
            EXPECT_NEAR(glm::dot(face.right, face.normal), 0.0f, 1e-6f);
            EXPECT_NEAR(face.right.y, 0.0f, 1e-6f);
            // Readers face the board: right x up points back into it.
            EXPECT_GT(glm::dot(glm::cross(face.right, face.up), face.normal), 0.5f);
            // The board is the box whose front face is just behind the text.
            const world::ShapeBoxes boxes = world::shapeBoxes(info);
            const world::Aabb board = boxes.boxes[boxes.count - 1];
            const vec3 lo = face.centre - vec3(face.size.x * 0.5f) * glm::abs(face.right) - face.up * (face.size.y * 0.5f);
            const vec3 hi = face.centre + vec3(face.size.x * 0.5f) * glm::abs(face.right) + face.up * (face.size.y * 0.5f);
            for (int k = 0; k < 3; ++k)
                if (face.normal[k] == 0.0f) {
                    EXPECT_GE(lo[k], board.min[k] - 1e-4f) << info.name << " axis " << k;
                    EXPECT_LE(hi[k], board.max[k] + 1e-4f) << info.name << " axis " << k;
                }
            const f32 frontPlane = face.normal.x + face.normal.y + face.normal.z > 0.0f
                                       ? glm::dot(board.max, glm::abs(face.normal))
                                       : glm::dot(board.min, glm::abs(face.normal));
            const f32 out = (glm::dot(face.centre, glm::abs(face.normal)) - frontPlane) *
                            (face.normal.x + face.normal.y + face.normal.z);
            EXPECT_GT(out, 0.0f) << info.name;
            EXPECT_LT(out, 0.01f) << info.name;
        }
    EXPECT_EQ(world::signFace(s.r.info(s.core.stone)).size, vec2(0.0f));
}

TEST(Signs, GameRegistersWoodSignsAfterOlderBlocks) {
    world::BlockRegistry r;
    const game::GameBlocks b = game::registerGameBlocks(r);
    ASSERT_EQ(b.signs.all.size(), 4u);
    EXPECT_EQ(r.info(b.signs.oak).name, "oak_sign");
    // After every older block (older saves keep their ids); only the farm
    // crops, added later, come after the signs and their 8 variants.
    EXPECT_EQ(static_cast<usize>(b.signs.all.back()) + 8, static_cast<usize>(b.crops.wheat[0]));
    EXPECT_EQ(r.texture(b.signs.pine, world::Face::PosZ), r.texture(*r.find("pine_planks"), world::Face::PosZ));
}

TEST(Signs, CraftedFromPlanksAndAStickAndDropTheFamilyItem) {
    world::BlockRegistry r;
    const game::GameBlocks b = game::registerGameBlocks(r);
    const auto content = game::loadGameContent(r, DC_CONTENT_FILE);
    ASSERT_NE(content, nullptr);
    const items::RecipeId recipe = content->recipes.find("oak_sign");
    ASSERT_LT(recipe, content->recipes.size());
    const items::Recipe& rc = content->recipes.get(recipe);
    EXPECT_EQ(rc.station, "workbench");
    EXPECT_EQ(rc.output.count, 3u);
    const items::ItemId item = content->items.itemForBlock(b.signs.oak);
    ASSERT_NE(item, items::kNoItem);
    EXPECT_EQ(rc.output.item, item);
    // A wall sign breaks into the oak_sign item.
    const BlockId wall = world::shapedVariant(r, b.signs.oak, Facing::South, true);
    EXPECT_EQ(content->dropFor(wall).item, item);
}

// ---- text store -----------------------------------------------------------------

TEST(Signs, SanitizeKeepsPrintableAsciiAndCutsLines) {
    const SignLines s = world::sanitizeSignLines(lines("Hello\tW\xC3\xB6rld!", "0123456789abcdefghij", "trailing   ", "\n"));
    EXPECT_EQ(s[0], "HelloWrld!");
    EXPECT_EQ(s[1], "0123456789abcde");
    EXPECT_EQ(s[2], "trailing");
    EXPECT_EQ(s[3], "");
    EXPECT_TRUE(world::signLinesEmpty(world::sanitizeSignLines(lines("   ", "\x01"))));
}

TEST(Signs, StoreSetsReplacesErasesAndGroupsByChunk) {
    world::SignStore store;
    EXPECT_TRUE(store.set({1, 2, 3}, lines("a")));
    EXPECT_FALSE(store.set({1, 2, 3}, lines("a"))); // unchanged
    EXPECT_TRUE(store.set({1, 2, 3}, lines("b")));
    EXPECT_TRUE(store.set({40, 2, 3}, lines("c")));
    EXPECT_TRUE(store.set({-1, 2, 3}, lines("d")));
    EXPECT_EQ(store.size(), 3u);
    ASSERT_NE(store.find({1, 2, 3}), nullptr);
    EXPECT_EQ((*store.find({1, 2, 3}))[0], "b");
    std::vector<world::SignText> out;
    store.collectChunk({0, 0, 0}, out);
    ASSERT_EQ(out.size(), 1u);
    EXPECT_EQ(out[0].voxel, ivec3(1, 2, 3));
    EXPECT_TRUE(store.set({1, 2, 3}, lines(""))); // empty text erases
    EXPECT_EQ(store.find({1, 2, 3}), nullptr);
    store.eraseChunk({-1, 0, 0});
    EXPECT_EQ(store.size(), 1u);
    u32 seen = 0;
    store.forEach([&](const world::SignText& t) { seen += t.voxel == ivec3(40, 2, 3); });
    EXPECT_EQ(seen, 1u);
    EXPECT_FALSE(store.erase({5, 5, 5}));
}

TEST(Signs, SaveFormatRoundTripsAndRejectsDamage) {
    const std::vector<world::SignText> in = {{{1, -70, 3}, lines("Welcome", "to", "Brookford", "!")},
                                             {{-5, 64, 1000}, lines("", "x")}};
    const std::vector<std::byte> bytes = world::encodeSigns(in);
    const auto out = world::decodeSigns(bytes);
    ASSERT_TRUE(out);
    EXPECT_EQ(*out, in);
    for (usize cut : {0u, 4u, 11u, 20u})
        EXPECT_FALSE(world::decodeSigns(std::span(bytes).first(cut))) << cut;
    EXPECT_FALSE(world::decodeSigns(std::span(bytes).first(bytes.size() - 1)));
    std::vector<std::byte> extra = bytes;
    extra.push_back(std::byte{0});
    EXPECT_FALSE(world::decodeSigns(extra));
    EXPECT_TRUE(world::decodeSigns(world::encodeSigns({}))->empty());
}

// ---- protocol -------------------------------------------------------------------

TEST(Signs, CommandsAndUpdatesCarrySignText) {
    net::PlayerCommand c;
    c.player = 7;
    c.sequence = 9;
    c.attack = true;
    c.sign = {true, {4, 5, -6}, lines("hi", "", "there")};
    const auto bytes = net::encodeMessage(net::ClientCommands{{c}});
    const auto msg = net::decodeMessage(bytes);
    ASSERT_TRUE(msg);
    const auto& back = std::get<net::ClientCommands>(*msg).commands.at(0);
    EXPECT_TRUE(back.sign.set);
    EXPECT_TRUE(back.attack);
    EXPECT_EQ(back.sign.voxel, ivec3(4, 5, -6));
    EXPECT_EQ(back.sign.lines, c.sign.lines);

    // Without sign text the command costs nothing extra.
    net::PlayerCommand plain = c;
    plain.sign = {};
    EXPECT_LT(net::encodeMessage(net::ClientCommands{{plain}}).size(), bytes.size());
    const auto plainBack = net::decodeMessage(net::encodeMessage(net::ClientCommands{{plain}}));
    ASSERT_TRUE(plainBack);
    EXPECT_FALSE(std::get<net::ClientCommands>(*plainBack).commands.at(0).sign.set);

    net::ServerUpdate u;
    u.tick = 3;
    u.signs = {{{1, 2, 3}, lines("a", "b", "c", "d")}, {{9, 9, 9}, {}}};
    const auto um = net::decodeMessage(net::encodeMessage(u));
    ASSERT_TRUE(um);
    EXPECT_EQ(std::get<net::ServerUpdate>(*um).signs, u.signs);
}

// ---- sim ------------------------------------------------------------------------

TEST(Signs, SimWritesTextOnSignsOnlyAndBreakingRemovesIt) {
    SignSim s;
    const ivec3 at = s.ground() + ivec3(0, 1, 0);
    // Text on plain ground is refused.
    sim::TickResult r = s.send({}, {true, s.ground(), lines("nope")});
    EXPECT_TRUE(r.signs.empty());
    EXPECT_EQ(s.sim->signs().size(), 0u);

    // Place a sign and write on it in the same command.
    r = s.send({net::EditKind::Place, s.ground(), {0, 1, 0}, s.sign}, {true, at, lines("Hello", "world")});
    ASSERT_TRUE(world::isSign(s.r.info(s.sim->world().getBlock(at))));
    ASSERT_EQ(r.signs.size(), 1u);
    EXPECT_EQ(r.signs[0].voxel, at);
    EXPECT_EQ(r.signs[0].lines[1], "world");
    ASSERT_NE(s.sim->signs().find(at), nullptr);

    // Re-editing replaces it (sanitized); the same text again is no change.
    r = s.send({}, {true, at, lines("Hi\x7F", "", "", "0123456789ABCDEFG")});
    ASSERT_EQ(r.signs.size(), 1u);
    EXPECT_EQ(r.signs[0].lines[0], "Hi");
    EXPECT_EQ(r.signs[0].lines[3], "0123456789ABCDE");
    EXPECT_TRUE(s.send({}, {true, at, lines("Hi", "", "", "0123456789ABCDE")}).signs.empty());

    // Out of reach: refused.
    EXPECT_TRUE(s.send({}, {true, at + ivec3(40, 0, 0), lines("far")}).signs.empty());

    // Breaking the sign removes its text and says so.
    r = s.send({net::EditKind::Break, at, {0, 1, 0}, world::kAir});
    EXPECT_EQ(s.sim->world().getBlock(at), world::kAir);
    ASSERT_EQ(r.signs.size(), 1u);
    EXPECT_TRUE(world::signLinesEmpty(r.signs[0].lines));
    EXPECT_EQ(s.sim->signs().size(), 0u);
}

TEST(Signs, TextIsSavedWithTheWorldAndLoadsBack) {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "dc_signs_test_world";
    std::filesystem::remove_all(dir);
    ivec3 at;
    {
        SignSim s(dir);
        at = s.ground() + ivec3(0, 1, 0);
        s.send({net::EditKind::Place, s.ground(), {0, 1, 0}, s.sign});
        ASSERT_TRUE(world::isSign(s.r.info(s.sim->world().getBlock(at))));
        s.send({}, {true, at, lines("Saved", "sign")});
        ASSERT_TRUE(s.sim->save());
    }
    EXPECT_TRUE(std::filesystem::exists(dir / "signs.dcs"));
    {
        SignSim s(dir);
        ASSERT_NE(s.sim->signs().find(at), nullptr);
        EXPECT_EQ((*s.sim->signs().find(at))[0], "Saved");
        EXPECT_TRUE(world::isSign(s.r.info(s.sim->world().getBlock(at))));
    }
    std::filesystem::remove_all(dir);
}

TEST(Signs, GeneratedSignsGetTextOnlyOnSignBlocks) {
    TestSigns t;
    sim::SimConfig c;
    c.viewRadiusChunks = 1;
    c.spawnCreatures = false;
    c.generator.surfaceAmplitude = 0;
    c.generator.caveDensity = 0.0f;
    const worldgen::Generator probe(t.r, c.seed, c.generator);
    const i32 y = probe.surfaceHeight(0, 0) + 1;
    const BlockId standing = world::shapedVariant(t.r, t.sign, Facing::South);
    // A pass that stands one sign at (1, y, 1); the hook also names a voxel with no sign.
    struct OneSign final : worldgen::FeaturePass {
        BlockId block;
        i32 y;
        void apply(const worldgen::Generator&, world::ChunkCoord coord, world::ChunkData& chunk) const override {
            if (world::chunkOf({1, y, 1}) == coord)
                chunk.set(world::localOf({1, y, 1}), block);
        }
    };
    auto pass = std::make_shared<OneSign>();
    pass->block = standing;
    pass->y = y;
    c.featurePasses.push_back(pass);
    u32 calls = 0;
    c.generatedSigns = [&](const worldgen::Generator&, world::ChunkCoord coord, std::vector<world::SignText>& out) {
        ++calls;
        if (world::chunkOf({1, y, 1}) == coord) {
            out.push_back({{1, y, 1}, lines("Town")});
            out.push_back({{2, y, 1}, lines("not a sign")});
        }
    };
    sim::Sim sim(t.r, c);
    const net::PlayerId p = sim.addPlayer("Dante");
    for (u32 i = 1; i <= 10; ++i) {
        net::PlayerCommand cmd;
        cmd.player = p;
        cmd.sequence = i;
        sim.tick(std::span(&cmd, 1));
    }
    EXPECT_GT(calls, 0u);
    ASSERT_NE(sim.signs().find({1, y, 1}), nullptr);
    EXPECT_EQ((*sim.signs().find({1, y, 1}))[0], "Town");
    EXPECT_EQ(sim.signs().find({2, y, 1}), nullptr);
}

// ---- replication ---------------------------------------------------------------

TEST(Signs, ReplicatorSendsTextWithNewChunksAndChangesInHeldOnes) {
    TestSigns t;
    world::World w(t.r);
    const world::ChunkCoord a(0, 0, 0), b(1, 0, 0);
    w.insertChunk(a, world::ChunkData{});
    w.insertChunk(b, world::ChunkData{});
    world::SignStore store;
    store.set({1, 1, 1}, lines("in a"));
    net::Replicator rep;
    rep.addClient(1);
    const std::vector<world::ChunkCoord> wantA = {a};
    net::ReplicationInput in;
    in.tick = 1;
    in.world = &w;
    in.wantedChunks = wantA;
    in.signs = &store;
    net::ServerUpdate u = rep.buildUpdate(1, in);
    ASSERT_EQ(u.signs.size(), 1u);
    EXPECT_EQ(u.signs[0].lines[0], "in a");

    // A change in a held chunk goes out; one in a chunk the client lacks does not.
    const std::vector<world::SignText> edits = {{{2, 2, 2}, lines("new")}, {{33, 1, 1}, lines("in b")}};
    in.tick = 2;
    in.signEdits = edits;
    u = rep.buildUpdate(1, in);
    ASSERT_EQ(u.signs.size(), 1u);
    EXPECT_EQ(u.signs[0].voxel, ivec3(2, 2, 2));
}

TEST(Signs, TextReplicatesToOtherClientsAndGoesWithTheBlock) {
    TestSigns t;
    sim::ServerConfig sc;
    sc.sim.viewRadiusChunks = 2;
    sc.sim.spawnCreatures = false;
    sc.sim.generator.surfaceAmplitude = 0;
    sc.sim.generator.caveDensity = 0.0f;
    const worldgen::Generator gen(t.r, sc.sim.seed, sc.sim.generator);
    const ivec3 ground{2, gen.surfaceHeight(2, 0), 0}, at = ground + ivec3(0, 1, 0);
    net::LoopbackNetwork network;
    sim::Server server(t.r, sc, network.createServer());
    test::NetTestClient a(t.r, network.connectClient(), {"Dante"});
    test::NetTestClient b(t.r, network.connectClient(), {"Virgil"});
    auto run = [&](const std::function<bool()>& done, int ticks = 300) {
        for (int i = 0; i < ticks; ++i) {
            a.pump();
            a.tick();
            b.pump();
            b.tick();
            server.update(1.0 / 30.0);
            network.advanceTime(1.0 / 30.0);
            a.pump();
            b.pump();
            if (done())
                return true;
        }
        return false;
    };
    ASSERT_TRUE(run([&] {
        return a.welcomed() && b.welcomed() && a.world().world().hasChunk(world::chunkOf(ground)) &&
               b.world().world().hasChunk(world::chunkOf(ground));
    }));
    a.tick({net::EditKind::Place, ground, {0, 1, 0}, t.sign}, {}, {}, 0, {true, at, lines("Hello", "Virgil")});
    ASSERT_TRUE(run([&] { return b.world().signs().find(at) != nullptr; }, 20));
    EXPECT_EQ((*b.world().signs().find(at))[1], "Virgil");
    EXPECT_TRUE(world::isSign(t.r.info(b.world().world().getBlock(at))));

    b.tick({net::EditKind::Break, at, {0, 1, 0}, world::kAir});
    ASSERT_TRUE(run([&] { return a.world().signs().find(at) == nullptr; }, 20));
    EXPECT_EQ(a.world().world().getBlock(at), world::kAir);
}

// ---- editor ---------------------------------------------------------------------

namespace {
struct FakeSignAccess final : game::SignAccess {
    std::optional<game::SignToEdit> pending;
    std::vector<std::pair<ivec3, SignLines>> sent;
    std::optional<game::SignToEdit> takeSignEdit(u32) override { return std::exchange(pending, std::nullopt); }
    void requestSignText(u32, ivec3 v, const SignLines& l) override { sent.emplace_back(v, l); }
};

platform::InputSnapshot keyboard() {
    platform::InputSnapshot in;
    in.connected = true;
    in.device = platform::DeviceKind::KeyboardMouse;
    return in;
}
platform::InputSnapshot pad() {
    platform::InputSnapshot in;
    in.connected = true;
    in.device = platform::DeviceKind::Gamepad;
    return in;
}
platform::InputSnapshot pressing(platform::InputSnapshot in, platform::Action a) {
    in.pressed.set(static_cast<usize>(a));
    in.down.set(static_cast<usize>(a));
    return in;
}
} // namespace

TEST(SignUi, KeyboardWritesLinesAndEscSends) {
    FakeSignAccess access;
    game::SignUi ui(access, 1);
    platform::InputSnapshot in = keyboard();
    ui.handleInput(0, in, "", {}, 0.016f);
    EXPECT_FALSE(ui.isOpen(0));

    access.pending = game::SignToEdit{{3, 4, 5}, {}};
    in = pressing(keyboard(), platform::Action::Jump);
    in.move = vec2(0.0f, 1.0f);
    ui.handleInput(0, in, "ignored", {}, 0.016f); // opens; this frame's keys were for the game
    EXPECT_TRUE(ui.isOpen(0));
    EXPECT_TRUE(ui.keyboardTyping());
    EXPECT_FALSE(in.wasPressed(platform::Action::Jump)); // consumed
    EXPECT_EQ(in.move, vec2(0.0f));
    EXPECT_TRUE(ui.lines(0)[0].empty());

    in = keyboard();
    ui.handleInput(0, in, "Hellp\bo\nworld", {}, 0.016f);
    EXPECT_EQ(ui.lines(0)[0], "Hello");
    EXPECT_EQ(ui.lines(0)[1], "world");
    EXPECT_EQ(ui.line(0), 1u);
    // Up arrow goes back a line; typing is capped at the line length.
    ui.handleInput(0, in, "", {platform::ControlKind::Key, 82}, 0.016f);
    EXPECT_EQ(ui.line(0), 0u);
    ui.handleInput(0, in, " there, friend!!", {}, 0.016f);
    EXPECT_EQ(ui.lines(0)[0], "Hello there, fr");

    in = pressing(keyboard(), platform::Action::Pause);
    ui.handleInput(0, in, "", {}, 0.016f);
    EXPECT_FALSE(ui.isOpen(0));
    EXPECT_FALSE(in.wasPressed(platform::Action::Pause)); // Esc does not also open the pause menu
    ASSERT_EQ(access.sent.size(), 1u);
    EXPECT_EQ(access.sent[0].first, ivec3(3, 4, 5));
    EXPECT_EQ(access.sent[0].second, lines("Hello there, fr", "world"));
}

TEST(SignUi, EnterOnTheLastLineIsDoneAndUnchangedTextSendsNothing) {
    FakeSignAccess access;
    game::SignUi ui(access, 1);
    access.pending = game::SignToEdit{{0, 0, 0}, lines("a", "b", "c", "d")};
    platform::InputSnapshot in = keyboard();
    ui.handleInput(0, in, "", {}, 0.016f);
    ui.handleInput(0, in, "\n\n\n", {}, 0.016f);
    EXPECT_EQ(ui.line(0), 3u);
    EXPECT_TRUE(ui.isOpen(0));
    ui.handleInput(0, in, "\n", {}, 0.016f);
    EXPECT_FALSE(ui.isOpen(0));
    EXPECT_TRUE(access.sent.empty());
}

TEST(SignUi, ControllerTypesWithTheOnScreenKeyboard) {
    FakeSignAccess access;
    game::SignUi ui(access, 2);
    access.pending = game::SignToEdit{{1, 1, 1}, {}};
    platform::InputSnapshot in = pad();
    ui.handleInput(1, in, "", {}, 0.016f);
    ASSERT_TRUE(ui.isOpen(1));
    EXPECT_FALSE(ui.isOpen(0));
    EXPECT_FALSE(ui.keyboardTyping());

    auto step = [&](vec2 stick) {
        platform::InputSnapshot s = pad();
        s.move = stick;
        ui.handleInput(1, s, "", {}, 0.016f);
        s = pad();
        ui.handleInput(1, s, "", {}, 0.016f); // let go
    };
    auto tap = [&](platform::Action a) {
        platform::InputSnapshot s = pressing(pad(), a);
        ui.handleInput(1, s, "", {}, 0.016f);
    };
    // Row 1 is QWERTYUIOP: down once, right once = W; capitals by default.
    step({0.0f, -1.0f});
    step({1.0f, 0.0f});
    EXPECT_EQ(ui.key(1), ivec2(1, 1));
    tap(platform::Action::Jump);
    // Shift (bottom row, first key) then E.
    for (int i = 0; i < 3; ++i)
        step({0.0f, -1.0f});
    EXPECT_EQ(ui.key(1), ivec2(0, 4));
    tap(platform::Action::Jump);
    step({0.0f, 1.0f});
    step({0.0f, 1.0f});
    step({0.0f, 1.0f});
    step({1.0f, 0.0f});
    step({1.0f, 0.0f});
    EXPECT_EQ(ui.key(1), ivec2(2, 1)); // lower case now
    tap(platform::Action::Jump);
    EXPECT_EQ(ui.lines(1)[0], "We");
    tap(platform::Action::PickBlock); // X deletes
    EXPECT_EQ(ui.lines(1)[0], "W");
    tap(platform::Action::Inventory); // Y next line
    EXPECT_EQ(ui.line(1), 1u);
    tap(platform::Action::Crouch);    // B done
    EXPECT_FALSE(ui.isOpen(1));
    ASSERT_EQ(access.sent.size(), 1u);
    EXPECT_EQ(access.sent[0].second[0], "W");
}

TEST(SignUi, MouseClicksKeysAndDone) {
    FakeSignAccess access;
    game::SignUi ui(access, 1);
    access.pending = game::SignToEdit{{0, 0, 0}, {}};
    platform::InputSnapshot in = keyboard();
    ui.handleInput(0, in, "", {}, 0.016f);
    std::vector<render::UiQuad> quads;
    ui.build({1920, 1080}, 0.016f, quads);
    EXPECT_GT(quads.size(), 50u);
    auto click = [&](ivec2 key) {
        platform::InputSnapshot s = pressing(keyboard(), platform::Action::Break);
        s.hasCursor = true;
        s.cursor = ui.keyCentre(0, key);
        ui.handleInput(0, s, "", {}, 0.016f);
    };
    click({0, 0}); // "1"
    click({9, 0}); // "0"
    EXPECT_EQ(ui.lines(0)[0], "10");
    click({8, 4}); // Done
    EXPECT_FALSE(ui.isOpen(0));
    ASSERT_EQ(access.sent.size(), 1u);
    EXPECT_EQ(access.sent[0].second[0], "10");
}

// ---- text quads -----------------------------------------------------------------

TEST(Signs, TextQuadsSitOnTheBoardFacingOut) {
    TestSigns t;
    const BlockId id = world::shapedVariant(t.r, t.sign, Facing::East, true);
    std::vector<render::WorldQuad> quads;
    const ivec3 voxel(10, 5, -3);
    EXPECT_EQ(client::appendSignText(quads, t.r.info(id), voxel, lines("Hi there", "", "!")), 8u); // spaces draw nothing
    ASSERT_EQ(quads.size(), 8u);
    const world::SignFace face = world::signFace(t.r.info(id));
    for (const render::WorldQuad& q : quads) {
        EXPECT_EQ(q.texture, render::UiTexture::Font);
        const vec3 n = glm::cross(q.pos[1] - q.pos[0], q.pos[2] - q.pos[1]);
        EXPECT_GT(glm::dot(glm::normalize(n), face.normal), 0.99f); // counter-clockwise seen from the front
        for (const vec3& p : q.pos) {
            EXPECT_GE(p.y, static_cast<f32>(voxel.y));
            EXPECT_LE(p.y, static_cast<f32>(voxel.y) + 1.0f);
        }
    }
    // The first line reads left to right as seen from the front.
    EXPECT_GT(glm::dot(quads[1].pos[0] - quads[0].pos[0], face.right), 0.0f);

    // Only signs near a view, on blocks that are still signs.
    world::World w(t.r);
    w.insertChunk(world::chunkOf(voxel), world::ChunkData{});
    w.setBlock(voxel, id);
    world::SignStore store;
    store.set(voxel, lines("A"));
    store.set(voxel + ivec3(0, 1, 0), lines("B")); // air there
    quads.clear();
    const std::vector<vec3> near = {vec3(voxel) + vec3(3, 0, 0)}, far = {vec3(500.0f)};
    client::appendSignTexts(quads, w, store, near);
    EXPECT_EQ(quads.size(), 1u);
    quads.clear();
    client::appendSignTexts(quads, w, store, far);
    EXPECT_TRUE(quads.empty());
}

// ---- towns ----------------------------------------------------------------------

TEST(Signs, TownsPutUpWelcomeSignsWithTheirName) {
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    const worldgen::Generator gen(r, worldgen::Seed{0xDA17E5C0BEull});
    const auto towns = std::make_shared<game::TownPass>(r);
    const auto home = towns->townInCell(gen, {0, 0});
    ASSERT_TRUE(home);
    EXPECT_FALSE(home->name.empty());
    EXPECT_LE(home->name.size(), world::kSignLineChars);
    ASSERT_FALSE(home->signs.empty());
    EXPECT_EQ(game::townName(42, game::TownStyle::Timber), game::townName(42, game::TownStyle::Timber));

    worldgen::Generator withTowns(r, worldgen::Seed{0xDA17E5C0BEull});
    withTowns.addFeaturePass(towns);
    const auto source = game::townSignSource(towns);
    for (const game::TownSign& s : home->signs) {
        if (s.lines[1] == "Welcome to") // the rest are shop signs (trading)
            EXPECT_EQ(s.lines[2], home->name);
        else
            EXPECT_FALSE(s.lines[1].empty()) << "a shop sign names its trade";
        const world::ChunkData chunk = withTowns.generate(world::chunkOf(s.pos));
        EXPECT_EQ(chunk.get(world::localOf(s.pos)), s.block);
        EXPECT_TRUE(world::isSign(r.info(s.block)));
        // Stands on the ground with air above.
        const ivec3 below = s.pos - ivec3(0, 1, 0);
        EXPECT_TRUE(r.isSolid(withTowns.generate(world::chunkOf(below)).get(world::localOf(below))));
        std::vector<world::SignText> out;
        source(withTowns, world::chunkOf(s.pos), out);
        EXPECT_TRUE(std::any_of(out.begin(), out.end(), [&](const world::SignText& t) {
            return t.voxel == s.pos && t.lines == s.lines;
        }));
    }
}

// ---- on the GPU -----------------------------------------------------------------

// With a Vulkan device: a standing and a wall sign with text in a little
// scene, and the editor screen (keyboard and controller), written as PNGs to
// the temp folder (dc_signs) for a look.
TEST(Signs, RenderOnTheGpu) {
    render::OffscreenDesc d;
    d.width = 1280;
    d.height = 720;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    world::BlockRegistry reg;
    const game::GameBlocks b = game::registerGameBlocks(reg);
    ASSERT_TRUE(r->loadBlockTextures(reg.textureNames(), DC_BLOCK_TEXTURE_DIR));
    world::World w(reg);
    w.insertChunk({0, 0, 0}, world::ChunkData{});
    const BlockId grass = b.core.grass, bricks = *reg.find("stone_bricks");
    for (i32 z = 0; z < 32; ++z)
        for (i32 x = 0; x < 32; ++x)
            w.setBlock({x, 0, z}, grass);
    for (i32 x = 10; x <= 15; ++x)
        for (i32 y = 1; y <= 3; ++y)
            w.setBlock({x, y, 6}, bricks);
    world::SignStore store;
    const ivec3 standing(8, 1, 9), wall(12, 2, 7);
    w.setBlock(standing, world::shapedVariant(reg, b.signs.oak, Facing::South));
    w.setBlock(wall, world::shapedVariant(reg, b.signs.pine, Facing::South, true));
    store.set(standing, lines("", "Welcome to", "Honeyford", ""));
    store.set(wall, lines("Bakery", "--------", "Fresh pies", "every day!"));
    const meshing::MeshData mesh = meshing::meshChunk(w.gatherNeighborhood({0, 0, 0}), reg);
    r->upload({0, 0, 0}, mesh);
    const vec3 eye(10.2f, 2.4f, 12.6f);
    render::View v = render::makeLookAtView(eye, vec3(10.2f, 1.8f, 7.0f), {}, {d.width, d.height});
    v.drawCrosshair = false;
    std::vector<render::WorldQuad> quads;
    client::appendSignTexts(quads, w, store, std::span(&eye, 1));
    EXPECT_GT(quads.size(), 30u);
    r->setWorldQuads(quads);
    const auto dir = std::filesystem::temp_directory_path() / "dc_signs";
    std::filesystem::create_directories(dir);
    auto shot = [&](const char* name) {
        std::vector<u8> px;
        uvec2 size;
        r->render(std::span(&v, 1));
        EXPECT_TRUE(r->readback(px, size));
        render::writePng(dir / name, size.x, size.y, px);
    };
    shot("scene.png");

    FakeSignAccess access;
    game::SignUi ui(access, 1);
    ui.setTextures(reg);
    access.pending = game::SignToEdit{standing, lines("Welcome to", "Honeyford")};
    platform::InputSnapshot in = keyboard();
    ui.handleInput(0, in, "", {}, 0.016f);
    ui.handleInput(0, in, "", {platform::ControlKind::Key, 81}, 0.016f);
    ui.handleInput(0, in, "\nPop. 12", {}, 0.016f);
    std::vector<render::UiQuad> uiQuads;
    ui.build({d.width, d.height}, 0.016f, uiQuads);
    r->setUiQuads(uiQuads);
    shot("editor_keyboard.png");
    game::SignUi padUi(access, 1);
    padUi.setTextures(reg);
    access.pending = game::SignToEdit{wall, lines("Bakery")};
    in = pad();
    padUi.handleInput(0, in, "", {}, 0.016f);
    for (vec2 m : {vec2(0, -1), vec2(0, 0), vec2(1, 0), vec2(0, 0), vec2(1, 0), vec2(0, 0)}) {
        in = pad();
        in.move = m;
        padUi.handleInput(0, in, "", {}, 0.016f);
    }
    uiQuads.clear();
    padUi.build({d.width, d.height}, 0.016f, uiQuads);
    r->setUiQuads(uiQuads);
    shot("editor_controller.png");
    EXPECT_EQ(r->validationMessageCount(), 0u);
}
