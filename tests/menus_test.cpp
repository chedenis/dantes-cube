// Menus (game/client/menus.*, menu_ui.*), settings and world files
// (settings.*, worlds.*): driven with fake MenuInput frames, the mouse way and
// the controller way, plus (with a Vulkan device) screenshots of every screen.
#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <random>

#include "blocks.hpp"
#include "dc/core/file.hpp"
#include "menus.hpp"
#include "render_internal.hpp"

using namespace dc;
using namespace dc::game;
namespace stdfs = std::filesystem;

namespace {

struct TempDir {
    stdfs::path path;
    explicit TempDir(std::string_view name) {
        // Unique per test and run: ctest runs tests in parallel processes.
        const auto* info = ::testing::UnitTest::GetInstance()->current_test_info();
        path = stdfs::temp_directory_path() /
               std::format("dc_menus_{}_{}_{}", name, info ? info->name() : "x", std::random_device{}());
        stdfs::remove_all(path);
        stdfs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        stdfs::remove_all(path, ec);
    }
};

// A menu with a fake frame clock.
struct MenuFixture {
    world::BlockRegistry blocks;
    GameBlocks b = registerGameBlocks(blocks);
    TempDir dir{"menus"};
    GameSettings settings;
    Menus menus{blocks, settings, dir.path / "saves", dir.path / "saves" / "settings.cfg"};
    std::vector<render::UiQuad> quads;
    uvec2 fb{1280, 720};

    MenuRequest frame(MenuInput in = {}, bool inGame = false) {
        quads.clear();
        return menus.update(in, fb, 1.0f / 60.0f, inGame, quads);
    }
    static MenuInput pad(ivec2 nav = ivec2(0), bool confirm = false, bool back = false) {
        MenuInput in;
        in.nav = nav;
        in.confirm = confirm;
        in.back = back;
        in.fromPad = true;
        in.focusInput = true;
        return in;
    }
    static MenuInput click(vec2 at) {
        MenuInput in;
        in.hasPointer = true;
        in.pointer = at;
        in.pointerActive = true;
        in.click = true;
        in.clickHeld = true;
        return in;
    }
    // Frames until the menu settles (focus lands on the first widget).
    void settle() {
        frame();
        frame();
    }
};

} // namespace

// ---------------------------------------------------------------- settings

TEST(Settings, RoundTripKeepsEveryField) {
    GameSettings s;
    s.fullscreen = true;
    s.vsync = false;
    s.renderDistance = 12;
    s.fovDegrees = 90.0f;
    s.guiScale = 2;
    s.hud = HudSetting::Detailed;
    s.thirdPerson = true;
    s.masterVolume = 0.25f;
    s.mouseSensitivity = 1.5f;
    s.invertY = true;
    s.playerName = "Ches";
    s.splitScreenPlayers = 3;
    s.lastServer = "10.0.0.2:27020";
    s.bindings.keyboardMouse[static_cast<usize>(platform::Action::Jump)] = {platform::ControlKind::Key, 9};
    s.bindings.gamepad[static_cast<usize>(platform::Action::Place)] = {};
    s.bindings.move[0] = {platform::ControlKind::Key, 82};
    const GameSettings r = parseSettings(serializeSettings(s));
    EXPECT_EQ(r.fullscreen, true);
    EXPECT_EQ(r.vsync, false);
    EXPECT_EQ(r.renderDistance, 12u);
    EXPECT_FLOAT_EQ(r.fovDegrees, 90.0f);
    EXPECT_EQ(r.guiScale, 2u);
    EXPECT_EQ(r.hud, HudSetting::Detailed);
    EXPECT_TRUE(r.thirdPerson);
    EXPECT_FLOAT_EQ(r.masterVolume, 0.25f);
    EXPECT_FLOAT_EQ(r.mouseSensitivity, 1.5f);
    EXPECT_TRUE(r.invertY);
    EXPECT_EQ(r.playerName, "Ches");
    EXPECT_EQ(r.splitScreenPlayers, 3u);
    EXPECT_EQ(r.lastServer, "10.0.0.2:27020");
    for (usize a = 0; a < platform::kActionCount; ++a) {
        EXPECT_EQ(r.bindings.keyboardMouse[a], s.bindings.keyboardMouse[a]) << a;
        EXPECT_EQ(r.bindings.gamepad[a], s.bindings.gamepad[a]) << a;
    }
    EXPECT_EQ(r.bindings.move, s.bindings.move);
}

TEST(Settings, BadAndUnknownLinesAreIgnoredAndValuesClamped) {
    const GameSettings s = parseSettings("fov = 400\nrender_distance = 1\nnonsense = 3\nvsync = maybe\n"
                                         "bind_jump = banana\nsplit_screen_players = 9\n# comment\n");
    EXPECT_FLOAT_EQ(s.fovDegrees, 110.0f);
    EXPECT_EQ(s.renderDistance, 4u);
    EXPECT_TRUE(s.vsync);
    EXPECT_EQ(s.splitScreenPlayers, 4u);
    EXPECT_EQ(s.bindings.keyboardMouse[static_cast<usize>(platform::Action::Jump)],
              platform::Bindings::defaults().keyboardMouse[static_cast<usize>(platform::Action::Jump)]);
}

TEST(Settings, LocalPlayerNamesAndInputSettings) {
    GameSettings s;
    EXPECT_EQ(s.localPlayerName(0), "Player 1");
    EXPECT_EQ(s.localPlayerName(2), "Player 3");
    s.playerName = "Ches";
    EXPECT_EQ(s.localPlayerName(0), "Ches");
    EXPECT_EQ(s.localPlayerName(1), "Ches 2");
    s.mouseSensitivity = 2.0f;
    s.invertY = true;
    const platform::InputMapper::Settings in = s.inputSettings();
    EXPECT_FLOAT_EQ(in.mouseSensitivity, platform::InputMapper::Settings{}.mouseSensitivity * 2.0f);
    EXPECT_TRUE(in.invertY);
}

TEST(Settings, SaveAndLoadFile) {
    TempDir d("settings");
    GameSettings s;
    s.playerName = "Dana";
    ASSERT_TRUE(saveSettings(s, d.path / "sub" / "settings.cfg"));
    EXPECT_EQ(loadSettings(d.path / "sub" / "settings.cfg").playerName, "Dana");
    EXPECT_EQ(loadSettings(d.path / "missing.cfg").playerName, "Player 1");
}

// ---------------------------------------------------------------- worlds

TEST(Worlds, OptionsRoundTrip) {
    WorldOptions o;
    o.name = "Dragon Hills";
    o.seed = 0xFFFFFFFFFFFFFFF0ull;
    o.mode = GameMode::Creative;
    o.towns = false;
    o.creatures = false;
    o.nature = false;
    o.generator.biomes = false;
    o.generator.surfaceAmplitude = 40;
    o.generator.mountainHeight = 0;
    o.generator.caveDensity = 0.16f;
    o.generator.oreDensity = 2.5f;
    o.generator.lakeDensity = 0.0f;
    const WorldOptions r = parseWorldOptions(serializeWorldOptions(o));
    EXPECT_EQ(r.name, o.name);
    EXPECT_EQ(r.seed, o.seed);
    EXPECT_EQ(r.mode, GameMode::Creative);
    EXPECT_FALSE(r.towns);
    EXPECT_FALSE(r.creatures);
    EXPECT_FALSE(r.nature);
    EXPECT_FALSE(r.generator.biomes);
    EXPECT_EQ(r.generator.surfaceAmplitude, 40);
    EXPECT_EQ(r.generator.mountainHeight, 0);
    EXPECT_FLOAT_EQ(r.generator.caveDensity, 0.16f);
    EXPECT_FLOAT_EQ(r.generator.oreDensity, 2.5f);
    EXPECT_FLOAT_EQ(r.generator.lakeDensity, 0.0f);
}

TEST(Worlds, ListFindsMenuAndOlderWorldsOnly) {
    TempDir d("list");
    WorldOptions a;
    a.name = "Alpha";
    ASSERT_TRUE(writeWorldOptions(d.path / "Alpha", a));
    stdfs::create_directories(d.path / "world"); // an older world: only the server's metadata
    ASSERT_TRUE(fs::writeTextAtomic(d.path / "world" / "world.meta", "x"));
    stdfs::create_directories(d.path / "not a world");
    const std::vector<WorldEntry> w = listWorlds(d.path);
    ASSERT_EQ(w.size(), 2u);
    bool sawAlpha = false, sawOld = false;
    for (const WorldEntry& e : w) {
        sawAlpha |= e.options.name == "Alpha" && e.hasMeta;
        sawOld |= e.options.name == "world" && !e.hasMeta;
        EXPECT_GT(e.lastPlayed, 0);
    }
    EXPECT_TRUE(sawAlpha && sawOld);
}

TEST(Worlds, NewFolderIsSafeAndUnique) {
    TempDir d("folders");
    EXPECT_EQ(newWorldFolder(d.path, "My World").filename(), "My World");
    EXPECT_EQ(newWorldFolder(d.path, "../../etc").filename(), "______etc");
    EXPECT_EQ(newWorldFolder(d.path, "   ").filename(), "World");
    stdfs::create_directories(d.path / "My World");
    EXPECT_EQ(newWorldFolder(d.path, "My World").filename(), "My World (2)");
}

TEST(Worlds, DeleteOnlyInsideTheSavesFolder) {
    TempDir d("delete");
    stdfs::create_directories(d.path / "saves" / "Gone");
    stdfs::create_directories(d.path / "keep");
    EXPECT_FALSE(deleteWorld(d.path / "saves", d.path / "keep"));
    EXPECT_FALSE(deleteWorld(d.path / "saves", d.path / "saves"));
    EXPECT_TRUE(stdfs::exists(d.path / "keep"));
    EXPECT_TRUE(deleteWorld(d.path / "saves", d.path / "saves" / "Gone"));
    EXPECT_FALSE(stdfs::exists(d.path / "saves" / "Gone"));
}

TEST(Worlds, SeedFromText) {
    EXPECT_EQ(seedFromText("12345"), 12345u);
    EXPECT_EQ(seedFromText(" 42 "), 42u);
    EXPECT_EQ(seedFromText("-1"), ~0ull);
    EXPECT_EQ(seedFromText("dragons"), seedFromText("dragons"));
    EXPECT_NE(seedFromText("dragons"), seedFromText("dragon"));
    EXPECT_NE(seedFromText(""), seedFromText("")); // random each time
}

TEST(Worlds, AgoText) {
    EXPECT_EQ(agoText(1000, 1030), "just now");
    EXPECT_EQ(agoText(1000, 1000 + 5 * 60), "5 minutes ago");
    EXPECT_EQ(agoText(1000, 1000 + 3 * 3600), "3 hours ago");
    EXPECT_EQ(agoText(1000, 1000 + 30 * 3600), "yesterday");
    EXPECT_EQ(agoText(1000, 1000 + 9 * 86400), "9 days ago");
}

// ---------------------------------------------------------------- widget kit

TEST(MenuUi, ControllerFocusMovesToTheNearestWidgetAndActivates) {
    MenuUi ui;
    std::vector<render::UiQuad> out;
    const WidgetId a = widgetId("a"), b = widgetId("b"), c = widgetId("c");
    bool pressed[3] = {};
    auto frame = [&](MenuInput in) {
        ui.begin({1280, 720}, 0, in, 0.016f);
        pressed[0] = ui.button(a, Rect::at({100, 100}, {200, 40}), "A");
        pressed[1] = ui.button(b, Rect::at({100, 160}, {200, 40}), "B");
        pressed[2] = ui.button(c, Rect::at({340, 160}, {200, 40}), "C");
        ui.end(out);
    };
    frame(MenuFixture::pad());
    EXPECT_TRUE(ui.focused(a)) << "the first widget takes the focus";
    frame(MenuFixture::pad({0, 1}));
    EXPECT_TRUE(ui.focused(b));
    frame(MenuFixture::pad({1, 0}));
    EXPECT_TRUE(ui.focused(c));
    frame(MenuFixture::pad({0, -1}));
    EXPECT_TRUE(ui.focused(a)) << "up from C reaches A, the only widget above";
    frame(MenuFixture::pad({}, true));
    EXPECT_TRUE(pressed[0]);
    EXPECT_FALSE(pressed[1] || pressed[2]);
    EXPECT_FALSE(ui.usingPointer());
}

TEST(MenuUi, MouseHoverFocusesAndClickActivates) {
    MenuUi ui;
    std::vector<render::UiQuad> out;
    bool pressed = false;
    auto frame = [&](MenuInput in) {
        ui.begin({1280, 720}, 0, in, 0.016f);
        ui.button(widgetId("a"), Rect::at({100, 100}, {200, 40}), "A");
        pressed = ui.button(widgetId("b"), Rect::at({100, 160}, {200, 40}), "B");
        ui.end(out);
    };
    MenuInput hover;
    hover.hasPointer = hover.pointerActive = true;
    hover.pointer = {150, 180};
    frame(hover);
    EXPECT_TRUE(ui.focused(widgetId("b")));
    EXPECT_TRUE(ui.usingPointer());
    EXPECT_FALSE(pressed);
    frame(MenuFixture::click({150, 180}));
    EXPECT_TRUE(pressed);
    frame(MenuFixture::click({700, 500}));
    EXPECT_FALSE(pressed) << "a click on nothing does nothing";
}

TEST(MenuUi, SlidersTogglesAndChoicesChangeWithLeftRight) {
    MenuUi ui;
    std::vector<render::UiQuad> out;
    f32 v = 1.0f;
    bool t = false;
    u32 c = 0;
    static constexpr std::string_view opts[] = {"One", "Two", "Three"};
    auto frame = [&](MenuInput in) {
        ui.begin({1280, 720}, 0, in, 0.016f);
        ui.slider(widgetId("s"), Rect::at({100, 100}, {600, 40}), "Slider", v, 0.0f, 2.0f, 0.25f, "v");
        ui.toggle(widgetId("t"), Rect::at({100, 150}, {600, 40}), "Toggle", t);
        ui.choice(widgetId("c"), Rect::at({100, 200}, {600, 40}), "Choice", c, opts);
        ui.end(out);
    };
    frame(MenuFixture::pad());
    frame(MenuFixture::pad({1, 0}));
    EXPECT_FLOAT_EQ(v, 1.25f);
    EXPECT_TRUE(ui.focused(widgetId("s"))) << "left/right changes the value instead of moving";
    frame(MenuFixture::pad({0, 1}));
    frame(MenuFixture::pad({1, 0}));
    EXPECT_TRUE(t);
    frame(MenuFixture::pad({}, true));
    EXPECT_FALSE(t);
    frame(MenuFixture::pad({0, 1}));
    frame(MenuFixture::pad({-1, 0}));
    EXPECT_EQ(c, 2u) << "choices wrap around";
    // Mouse: drag the slider to its right end.
    MenuInput drag = MenuFixture::click({150, 120});
    frame(drag);
    drag.click = false;
    drag.pointer = {1000, 120};
    frame(drag);
    EXPECT_FLOAT_EQ(v, 2.0f);
}

TEST(MenuUi, TextFieldTypesWithTheKeyboardAndTheOnScreenKeyboard) {
    MenuUi ui;
    std::vector<render::UiQuad> out;
    std::string name = "Wo";
    auto frame = [&](MenuInput in) {
        ui.begin({1280, 720}, 0, in, 0.016f);
        ui.textField(widgetId("name"), Rect::at({100, 100}, {600, 40}), "Name", name, 8, MenuUi::Charset::Name);
        ui.button(widgetId("ok"), Rect::at({100, 160}, {200, 40}), "OK");
        ui.end(out);
    };
    // Mouse and keyboard: click the field, type, Enter ends editing.
    frame(MenuFixture::click({500, 120}));
    EXPECT_TRUE(ui.typing());
    EXPECT_FALSE(ui.keyboardOpen());
    MenuInput typed;
    typed.text = "rld\b\bx/!";
    frame(typed);
    EXPECT_EQ(name, "Worx!") << "backspace deletes, '/' is not allowed in names";
    typed.text = "\n";
    frame(typed);
    EXPECT_FALSE(ui.typing());
    // Controller: A opens the on-screen keyboard on "1"... move to "q" and type it.
    frame(MenuFixture::pad());
    ui.setFocus(widgetId("name"));
    frame(MenuFixture::pad({}, true));
    EXPECT_TRUE(ui.keyboardOpen());
    frame(MenuFixture::pad({}, true)); // types the key under the frame: row 1 col 0 = 'q'
    EXPECT_EQ(name, "Worx!q");
    MenuInput del = MenuFixture::pad();
    del.alt = true; // X deletes
    frame(del);
    EXPECT_EQ(name, "Worx!");
    frame(MenuFixture::pad({}, false, true)); // B: done
    EXPECT_FALSE(ui.keyboardOpen());
    EXPECT_FALSE(ui.typing());
}

TEST(MenuInputReader, PadAndKeyboardMapToMenuActions) {
    MenuInputReader r;
    std::vector<platform::InputSnapshot> s(2);
    s[0].connected = true;
    s[0].device = platform::DeviceKind::KeyboardMouse;
    s[1].connected = true;
    s[1].device = platform::DeviceKind::Gamepad;
    s[1].move = {0.0f, -1.0f}; // stick down
    MenuInput m = r.read(s, "", {}, false, 0.016f);
    EXPECT_EQ(m.nav, ivec2(0, 1));
    EXPECT_TRUE(m.fromPad);
    m = r.read(s, "", {}, false, 0.016f);
    EXPECT_EQ(m.nav, ivec2(0)) << "held: waits before repeating";
    for (int i = 0; i < 30; ++i)
        m = r.read(s, "", {}, false, 0.016f);
    s[1].move = {};
    m = r.read(s, "", {platform::ControlKind::Key, 40}, false, 0.016f); // Enter
    EXPECT_TRUE(m.confirm);
    EXPECT_FALSE(m.fromPad);
    m = r.read(s, "", {platform::ControlKind::Key, 40}, true, 0.016f);
    EXPECT_FALSE(m.confirm) << "while typing, Enter arrives as text";
    m = r.read(s, "", {platform::ControlKind::PadButton, static_cast<u16>(platform::PadControl::East)}, false, 0.016f);
    EXPECT_TRUE(m.back);
    s[0].hasCursor = true;
    s[0].cursor = {10, 20};
    s[0].pressed.set(static_cast<usize>(platform::Action::Break));
    m = r.read(s, "", {}, false, 0.016f);
    EXPECT_TRUE(m.click);
    EXPECT_TRUE(m.hasPointer);
}

// ---------------------------------------------------------------- screens

TEST(Menus, ControllerWalkFromTitleToCreateWorld) {
    MenuFixture f;
    f.settle();
    EXPECT_EQ(f.menus.screen(), MenuScreen::Title);
    f.frame(MenuFixture::pad({}, true)); // Singleplayer
    EXPECT_EQ(f.menus.screen(), MenuScreen::Worlds);
    f.settle();
    EXPECT_TRUE(f.menus.ui().focused(widgetId("worlds.create"))) << "no worlds: New World has the focus";
    f.frame(MenuFixture::pad({}, true));
    EXPECT_EQ(f.menus.screen(), MenuScreen::CreateWorld);
    f.settle();
    // Turn towns off: Create World has the focus; walk up to the Towns toggle.
    EXPECT_TRUE(f.menus.ui().focused(widgetId("create.go")));
    f.menus.ui().setFocus(widgetId("create.towns"));
    f.frame(MenuFixture::pad({-1, 0}));
    EXPECT_FALSE(f.menus.draftWorld().towns);
    f.menus.ui().setFocus(widgetId("create.go"));
    f.frame();
    const MenuRequest req = f.frame(MenuFixture::pad({}, true));
    ASSERT_EQ(req.kind, MenuRequest::Kind::CreateWorld);
    EXPECT_FALSE(req.options.towns);
    EXPECT_EQ(req.options.name, "New World 1");
    EXPECT_EQ(req.worldDir.parent_path(), f.dir.path / "saves");
    EXPECT_FALSE(req.host);
    // B goes back up the screens.
    f.frame(MenuFixture::pad({}, false, true));
    EXPECT_EQ(f.menus.screen(), MenuScreen::Worlds);
    f.frame(MenuFixture::pad({}, false, true));
    EXPECT_EQ(f.menus.screen(), MenuScreen::Title);
}

TEST(Menus, WorldListPlaysAndDeletesWithConfirmation) {
    MenuFixture f;
    WorldOptions o;
    o.name = "Keep";
    writeWorldOptions(f.dir.path / "saves" / "Keep", o);
    o.name = "Bin";
    writeWorldOptions(f.dir.path / "saves" / "Bin", o);
    f.menus.openScreen(MenuScreen::Worlds);
    f.settle();
    ASSERT_EQ(f.menus.worlds().size(), 2u);
    // X on the focused world asks first; Cancel keeps it.
    const std::string first = f.menus.worlds()[0].options.name;
    MenuInput x = MenuFixture::pad();
    x.alt = true;
    f.frame(x);
    f.frame();
    f.frame(MenuFixture::pad({}, false, true)); // B cancels the dialog
    f.frame();
    EXPECT_EQ(f.menus.screen(), MenuScreen::Worlds);
    EXPECT_EQ(f.menus.worlds().size(), 2u);
    f.frame(x);
    f.frame();
    f.menus.ui().setFocus(widgetId("confirm.ok"));
    f.frame();
    f.frame(MenuFixture::pad({}, true));
    ASSERT_EQ(f.menus.worlds().size(), 1u);
    EXPECT_NE(f.menus.worlds()[0].options.name, first);
    EXPECT_FALSE(stdfs::exists(f.dir.path / "saves" / first));
    // A on the row plays it.
    f.settle();
    f.menus.ui().setFocus(0);
    f.frame();
    const MenuRequest req = f.frame(MenuFixture::pad({}, true));
    ASSERT_EQ(req.kind, MenuRequest::Kind::PlayWorld);
    EXPECT_EQ(req.worldDir, f.menus.worlds()[0].dir);
}

TEST(Menus, RebindAKeyInSettings) {
    MenuFixture f;
    f.menus.openScreen(MenuScreen::Settings);
    f.settle();
    // Controls tab via RB.
    MenuInput rb = MenuFixture::pad();
    rb.tabNext = true;
    f.frame(rb);
    f.frame(rb);
    const usize jump = static_cast<usize>(platform::Action::Jump);
    const WidgetId jumpKb = widgetId("bind.kb", static_cast<u64>(jump + 100));
    f.menus.ui().setFocus(jumpKb);
    f.frame(MenuFixture::pad()); // scrolls the row into view
    f.frame(MenuFixture::pad());
    f.frame(MenuFixture::pad({}, true)); // start listening
    MenuInput key;
    key.lastPressed = {platform::ControlKind::Key, 9}; // F
    f.frame(key);
    EXPECT_EQ(f.settings.bindings.keyboardMouse[jump], (platform::Control{platform::ControlKind::Key, 9}));
    EXPECT_TRUE(f.menus.takeSettingsChanged());
    // A pad button is not a keyboard binding: ignored, still listening; Esc cancels.
    f.frame(MenuFixture::pad({}, true));
    MenuInput padKey;
    padKey.lastPressed = {platform::ControlKind::PadButton, 3};
    f.frame(padKey);
    EXPECT_EQ(f.settings.bindings.keyboardMouse[jump].kind, platform::ControlKind::Key);
    MenuInput esc;
    esc.lastPressed = {platform::ControlKind::Key, 41};
    f.frame(esc);
    // Back saves the file.
    f.frame();
    f.frame(MenuFixture::pad({}, false, true));
    EXPECT_EQ(loadSettings(f.dir.path / "saves" / "settings.cfg").bindings.keyboardMouse[jump],
              (platform::Control{platform::ControlKind::Key, 9}));
}

TEST(Menus, PauseResumesOnBackAndQuitsOnRequest) {
    MenuFixture f;
    f.menus.showPause(false);
    f.settle();
    EXPECT_EQ(f.frame(MenuFixture::pad({}, false, true), true).kind, MenuRequest::Kind::Resume);
    f.menus.showPause(false);
    f.settle();
    f.menus.ui().setFocus(widgetId("pause.quit"));
    f.frame({}, true);
    EXPECT_EQ(f.frame(MenuFixture::pad({}, true), true).kind, MenuRequest::Kind::SaveAndQuit);
}

TEST(Menus, JoinSendsTheAddressAndRemembersIt) {
    MenuFixture f;
    f.menus.openScreen(MenuScreen::Join);
    f.settle();
    const MenuRequest req = f.frame(MenuFixture::pad({}, true)); // Join Server has the focus
    ASSERT_EQ(req.kind, MenuRequest::Kind::JoinServer);
    EXPECT_EQ(req.address, "127.0.0.1:27020");
    EXPECT_EQ(f.settings.lastServer, "127.0.0.1:27020");
}

// With a Vulkan device: every screen, the mouse way and the controller way,
// written as PNGs to the temp folder (dc_menus) for a look.
TEST(Menus, RendersEveryScreenOnTheGpu) {
    MenuFixture f;
    render::OffscreenDesc d;
    d.width = f.fb.x;
    d.height = f.fb.y;
    auto r = render::createOffscreenRenderer(d);
    if (!r)
        GTEST_SKIP() << "no Vulkan 1.3 device";
    r->loadBlockTextures(f.blocks.textureNames(), DC_BLOCK_TEXTURE_DIR);
    WorldOptions o;
    for (const char* n : {"Meadow Hollow", "Deep Dig", "Creative Castle"}) {
        o.name = n;
        o.mode = std::string_view(n).starts_with("Creative") ? GameMode::Creative : GameMode::Survival;
        o.seed = seedFromText(n);
        writeWorldOptions(f.dir.path / "saves" / n, o);
    }
    const auto out = stdfs::temp_directory_path() / "dc_menus";
    stdfs::create_directories(out);
    render::View v;
    v.drawCrosshair = false;
    auto shot = [&](const char* name, bool inGame = false) {
        r->setUiQuads(f.quads);
        r->render(inGame ? std::span(&v, 1) : std::span<const render::View>{});
        std::vector<u8> px;
        uvec2 size;
        ASSERT_TRUE(r->readback(px, size));
        render::writePng(out / name, size.x, size.y, px);
        // The menus cover the screen with something other than the clear colour.
        EXPECT_NE(px[(size_t(size.y / 2) * size.x + size.x / 2) * 4 + 3], 0u);
    };
    f.settle();
    f.frame(MenuFixture::pad({0, 1}));
    shot("title_pad.png");
    f.menus.openScreen(MenuScreen::Worlds);
    f.settle();
    shot("worlds.png");
    f.menus.openScreen(MenuScreen::CreateWorld);
    f.settle();
    f.menus.ui().setFocus(widgetId("create.seed"));
    f.frame(MenuFixture::pad());
    f.frame(MenuFixture::pad({}, true)); // on-screen keyboard
    f.frame(MenuFixture::pad({2, 0}));
    shot("create_keyboard.png");
    f.menus.openScreen(MenuScreen::Join);
    f.settle();
    shot("join.png");
    f.menus.openScreen(MenuScreen::Settings);
    f.settle();
    for (const char* tab : {"settings_graphics.png", "settings_audio.png", "settings_controls.png", "settings_players.png"}) {
        shot(tab);
        MenuInput rb = MenuFixture::pad();
        rb.tabNext = true;
        f.frame(rb);
        f.frame(MenuFixture::pad());
    }
    f.menus.showPause(false);
    f.settle();
    f.frame({}, true);
    shot("pause.png", true);
    f.menus.showLoading("Growing the world");
    f.frame();
    shot("loading.png");
}
