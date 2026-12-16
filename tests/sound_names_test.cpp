// Sound effect names (game/client/sound_events.*): materials.cfg parsing and
// globs, block -> material, SoundEvent -> dotted name and request, UI cues.
#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <array>

#include "blocks.hpp"
#include "dc/audio/sfx.hpp"
#include "dc/core/file.hpp"
#include "dc/creatures/catalog.hpp"
#include "menu_ui.hpp"
#include "sound_events.hpp"

using namespace dc;
using namespace dc::game;
using client::SoundEvent;
using client::SoundKind;

namespace {

constexpr std::string_view kCfg = R"(# test table
grass  = grass_block* *grass* moss*
wood   = *_planks *_log   # trailing comment
stone  = stone cobble*
plant  = kelp *flower*
this line is bad
= nomaterial
lonely =
)";

struct Blocks {
    world::BlockRegistry reg;
    world::BlockId stone, planks, stairs, water, lava, kelp, mystery;
    Blocks() {
        stone = reg.add(world::BlockDesc::uniform("stone", "stone"));
        planks = reg.add(world::BlockDesc::uniform("oak_planks", "oak_planks"));
        world::BlockDesc st = world::BlockDesc::uniform("fancy_steps_north", "oak_planks");
        st.family = "oak_planks"; // named oddly: only the family name matches "wood"
        stairs = reg.add(st);
        world::BlockDesc w = world::BlockDesc::uniform("water", "water");
        w.fluid = world::Fluid::Water;
        w.fluidLevel = world::kFluidFull;
        water = reg.add(w);
        world::BlockDesc l = world::BlockDesc::uniform("lava", "lava");
        l.fluid = world::Fluid::Lava;
        l.fluidLevel = world::kFluidFull;
        lava = reg.add(l);
        world::BlockDesc k = world::BlockDesc::uniform("kelp", "kelp"); // waterlogged plant: fluid wins
        k.fluid = world::Fluid::Water;
        k.fluidLevel = world::kFluidFull;
        kelp = reg.add(k);
        mystery = reg.add(world::BlockDesc::uniform("mystery_goo", "goo"));
    }
};

BlockMaterials table(const Blocks& b) {
    BlockMaterials m = BlockMaterials::parse(kCfg);
    m.resolve(b.reg);
    return m;
}

SoundEvent event(SoundKind kind, world::BlockId block = world::kAir) {
    SoundEvent e;
    e.kind = kind;
    e.block = block;
    e.position = vec3(1.0f, 2.0f, 3.0f);
    return e;
}

} // namespace

TEST(SoundNames, GlobMatch) {
    EXPECT_TRUE(globMatch("stone", "stone"));
    EXPECT_FALSE(globMatch("stone", "stones"));
    EXPECT_TRUE(globMatch("*", ""));
    EXPECT_TRUE(globMatch("*_log", "oak_log"));
    EXPECT_FALSE(globMatch("*_log", "oak_log_top"));
    EXPECT_TRUE(globMatch("grass_block*", "grass_block"));
    EXPECT_TRUE(globMatch("*grass*", "tall_grass_top"));
    EXPECT_TRUE(globMatch("a*b*c", "axxbyyc"));
    EXPECT_FALSE(globMatch("a*b*c", "axxbyy"));
}

TEST(SoundNames, ParseCountsBadLinesAndFirstMatchWins) {
    u32 bad = 0;
    const BlockMaterials m = BlockMaterials::parse(kCfg, &bad);
    EXPECT_EQ(m.ruleCount(), 4u);
    EXPECT_EQ(bad, 3u);
    EXPECT_EQ(m.match("grass_block"), "grass");
    EXPECT_EQ(m.match("moss_carpet"), "grass");
    EXPECT_EQ(m.match("birch_planks"), "wood");
    EXPECT_EQ(m.match("cobblestone"), "stone");
    EXPECT_EQ(m.match("sunflower"), "plant");
    EXPECT_EQ(m.match("seagrass"), "grass"); // grass line comes before plant
    EXPECT_EQ(m.match("glass"), "");
}

TEST(SoundNames, BlockMaterialsFluidsFamilyAndUnmatched) {
    const Blocks b;
    const BlockMaterials m = table(b);
    EXPECT_EQ(m.material(b.stone), "stone");
    EXPECT_EQ(m.material(b.planks), "wood");
    EXPECT_EQ(m.material(b.stairs), "wood");   // by its family's name
    EXPECT_EQ(m.material(b.water), "water");   // fluid rule
    EXPECT_EQ(m.material(b.lava), "lava");
    EXPECT_EQ(m.material(b.kelp), "water");    // fluid before the table
    EXPECT_EQ(m.material(b.mystery), "");      // no line matches
    EXPECT_EQ(m.material(world::kAir), "");
    EXPECT_EQ(m.material(static_cast<world::BlockId>(9999)), "");
    // Without a table only fluids have a material.
    BlockMaterials none;
    none.resolve(b.reg);
    EXPECT_EQ(none.material(b.stone), "");
    EXPECT_EQ(none.material(b.lava), "lava");
}

TEST(SoundNames, EveryKindHasItsName) {
    const Blocks b;
    const BlockMaterials m = table(b);
    const std::vector<std::string> arch = {"", "rabbit"};
    std::string buf;
    auto name = [&](SoundEvent e) { return std::string(soundName(e, m, arch, buf)); };
    EXPECT_EQ(name(event(SoundKind::BlockBreak, b.stone)), "block.break.stone");
    EXPECT_EQ(name(event(SoundKind::BlockPlace, b.stairs)), "block.place.wood");
    EXPECT_EQ(name(event(SoundKind::BlockHit, b.planks)), "block.hit.wood");
    EXPECT_EQ(name(event(SoundKind::Footstep, b.stone)), "step.stone");
    EXPECT_EQ(name(event(SoundKind::Footstep, b.mystery)), "step"); // empty material: no suffix
    EXPECT_EQ(name(event(SoundKind::Land, b.planks)), "land.wood");
    EXPECT_EQ(name(event(SoundKind::Splash, b.water)), "splash.water");
    EXPECT_EQ(name(event(SoundKind::Splash, b.lava)), "splash.lava");
    EXPECT_EQ(name(event(SoundKind::Swim, b.water)), "swim");
    EXPECT_EQ(name(event(SoundKind::Swing)), "combat.swing");
    EXPECT_EQ(name(event(SoundKind::MeleeHit)), "combat.hit");
    EXPECT_EQ(name(event(SoundKind::BowDraw)), "bow.draw");
    EXPECT_EQ(name(event(SoundKind::BowShoot)), "bow.shoot");
    EXPECT_EQ(name(event(SoundKind::ArrowHit, b.stone)), "arrow.hit");
    EXPECT_EQ(name(event(SoundKind::PlayerHurt)), "player.hurt");
    EXPECT_EQ(name(event(SoundKind::PlayerDeath)), "player.death");
    SoundEvent c = event(SoundKind::CreatureIdle);
    c.archetype = 1;
    EXPECT_EQ(name(c), "creature.idle.rabbit");
    c.kind = SoundKind::CreatureHurt;
    EXPECT_EQ(name(c), "creature.hurt.rabbit");
    c.kind = SoundKind::CreatureDeath;
    EXPECT_EQ(name(c), "creature.death.rabbit");
    c.archetype = 7; // unknown: the parent cue
    EXPECT_EQ(name(c), "creature.death");
    EXPECT_EQ(name(event(SoundKind::ItemPickup)), "item.pickup");
    EXPECT_EQ(name(event(SoundKind::ItemDrop)), "item.drop");
    EXPECT_EQ(name(event(SoundKind::Eat)), "eat");
    EXPECT_EQ(name(event(SoundKind::ContainerOpen, b.stone)), "container.open");
    EXPECT_EQ(name(event(SoundKind::ContainerClose, b.stone)), "container.close");
    EXPECT_EQ(name(event(SoundKind::ToolBreak)), "tool.break");
}

TEST(SoundNames, BufferIsReused) {
    const Blocks b;
    const BlockMaterials m = table(b);
    std::string buf;
    buf.reserve(64);
    const char* data = buf.data();
    for (int i = 0; i < 100; ++i)
        soundName(event(SoundKind::BlockBreak, b.stone), m, {}, buf);
    EXPECT_EQ(buf.data(), data);
}

TEST(SoundNames, ArchetypeNamesFromCatalog) {
    const creatures::Catalog& c = creatures::defaultCatalog();
    const std::vector<std::string> names = archetypeNames(c);
    ASSERT_EQ(names.size(), c.size());
    EXPECT_EQ(names[0], ""); // kNoArchetype
    ASSERT_GT(c.size(), 1u);
    for (usize i = 1; i < c.size(); ++i)
        EXPECT_EQ(names[i], c.get(static_cast<creatures::ArchetypeId>(i)).name);
}

TEST(SoundNames, OwnBodySoundsAreCentredOnlyInSinglePlayer) {
    SoundEvent hurt = event(SoundKind::PlayerHurt);
    hurt.local = 0;
    EXPECT_FALSE(toRequest(hurt, "player.hurt", 1).position.has_value());
    ASSERT_TRUE(toRequest(hurt, "player.hurt", 2).position.has_value()); // split screen: in the world
    EXPECT_EQ(*toRequest(hurt, "player.hurt", 2).position, hurt.position);
    hurt.local = client::kNoLocalPlayer; // a remote player: in the world
    EXPECT_TRUE(toRequest(hurt, "player.hurt", 1).position.has_value());
    for (SoundKind k : {SoundKind::PlayerDeath, SoundKind::Eat, SoundKind::ItemPickup, SoundKind::ItemDrop,
                        SoundKind::ToolBreak, SoundKind::BowDraw, SoundKind::Swing}) {
        SoundEvent e = event(k);
        e.local = 0;
        EXPECT_FALSE(toRequest(e, "x", 1).position.has_value()) << static_cast<int>(k);
    }
    SoundEvent shoot = event(SoundKind::BowShoot); // not an own-body sound
    shoot.local = 0;
    EXPECT_TRUE(toRequest(shoot, "bow.shoot", 1).position.has_value());
}

TEST(SoundNames, LocalFootstepsAreQuieter) {
    SoundEvent step = event(SoundKind::Footstep);
    EXPECT_FLOAT_EQ(toRequest(step, "step", 1).volume, 1.0f);
    step.local = 0;
    const audio::SoundRequest r = toRequest(step, "step", 1);
    EXPECT_FLOAT_EQ(r.volume, kLocalFootstepVolume);
    EXPECT_TRUE(r.position.has_value()); // steps stay in the world
    EXPECT_EQ(r.name, "step");
}

namespace {

struct UiFrame {
    MenuUi ui;
    std::vector<render::UiQuad> out;
    const Rect button = Rect::at(vec2(100.0f, 100.0f), vec2(200.0f, 40.0f));

    std::vector<UiSound> frame(vec2 pointer, bool click, bool enabled = true) {
        MenuInput in;
        in.hasPointer = true;
        in.pointer = pointer;
        in.pointerActive = true;
        in.click = click;
        in.clickHeld = click;
        ui.begin(uvec2(1280, 720), 0, in, 1.0f / 60.0f);
        ui.button(widgetId("test.button"), button, "Play", ButtonStyle::Normal, enabled);
        ui.end(out);
        std::vector<UiSound> s;
        ui.takeSounds(s);
        return s;
    }
};

} // namespace

TEST(SoundNames, MenuButtonPressQueuesClick) {
    UiFrame f;
    EXPECT_TRUE(f.frame(vec2(0.0f), false).empty());
    EXPECT_EQ(f.frame(f.button.centre(), false), std::vector<UiSound>{UiSound::Hover}); // pointer moved onto it
    EXPECT_TRUE(f.frame(f.button.centre(), false).empty());                             // still on it
    EXPECT_EQ(f.frame(f.button.centre(), true), std::vector<UiSound>{UiSound::Click});
    EXPECT_EQ(uiSoundName(UiSound::Click), "ui.click");
    EXPECT_TRUE(f.ui.sounds().empty()); // taken
}

TEST(SoundNames, DisabledButtonPressIsAnError) {
    UiFrame f;
    EXPECT_EQ(f.frame(f.button.centre(), true, false), std::vector<UiSound>{UiSound::Error});
    EXPECT_EQ(uiSoundName(UiSound::Error), "ui.error");
}

TEST(SoundNames, ToggleAndSliderStepsClick) {
    MenuUi ui;
    std::vector<render::UiQuad> out;
    const Rect r = Rect::at(vec2(100.0f, 100.0f), vec2(600.0f, 40.0f));
    bool on = false;
    f32 v = 0.5f;
    MenuInput in;
    in.hasPointer = true;
    in.pointer = r.centre();
    in.pointerActive = true;
    in.click = true;
    in.clickHeld = true;
    ui.begin(uvec2(1280, 720), 0, in, 0.016f);
    EXPECT_TRUE(ui.toggle(widgetId("t"), r, "Toggle", on));
    ui.end(out);
    std::vector<UiSound> s;
    ui.takeSounds(s);
    EXPECT_EQ(s, std::vector<UiSound>{UiSound::Click});

    // A keyboard step on a focused slider.
    MenuInput k;
    k.nav = ivec2(1, 0);
    k.focusInput = true;
    ui.setFocus(widgetId("s"));
    ui.begin(uvec2(1280, 720), 0, k, 0.016f);
    EXPECT_TRUE(ui.slider(widgetId("s"), r, "Volume", v, 0.0f, 1.0f, 0.1f, "50%"));
    ui.end(out);
    s.clear();
    ui.takeSounds(s);
    EXPECT_EQ(s, std::vector<UiSound>{UiSound::Click});
    EXPECT_NEAR(v, 0.6f, 1e-5f);

    // A value off the step grid snapped without any input makes no sound.
    f32 odd = 0.53f;
    ui.begin(uvec2(1280, 720), 0, MenuInput{}, 0.016f);
    ui.slider(widgetId("s2"), Rect::at(vec2(0.0f, 300.0f), vec2(600.0f, 40.0f)), "Odd", odd, 0.0f, 1.0f, 0.1f, "");
    ui.end(out);
    s.clear();
    ui.takeSounds(s);
    EXPECT_TRUE(std::find(s.begin(), s.end(), UiSound::Click) == s.end());
}

namespace {

struct FakeAccess final : InventoryAccess {
    u32 crafts = 0, moves = 0;
    const net::InventorySnapshot* inventory(u32) const override { return nullptr; }
    u32 selectedSlot(u32) const override { return 0; }
    void requestCraft(u32, items::RecipeId, u8) override { ++crafts; }
    void requestMoveSlot(u32, u8, u8, u8) override { ++moves; }
    void requestDrop(u32, u8, u8) override {}
    u32 enchants = 0, trades = 0;
    std::optional<world::BlockId> stationUse;
    void requestEnchant(u32, u8) override { ++enchants; }
    void requestTrade(u32, u16, u8) override { ++trades; }
    bool stationNear(u32, world::BlockId station) const override { return station == 7; }
    std::optional<world::BlockId> takeStationUse(u32) override {
        std::optional<world::BlockId> b = stationUse;
        stationUse.reset();
        return b;
    }
};

} // namespace

TEST(SoundNames, InventoryRequestsQueueUiCues) {
    FakeAccess inner;
    std::vector<UiSound> queue;
    SoundingInventoryAccess a(inner, queue);
    a.requestCraft(0, 0, 1);
    a.requestMoveSlot(0, 1, 2);
    EXPECT_EQ(inner.crafts, 1u);
    EXPECT_EQ(inner.moves, 1u);
    EXPECT_EQ(queue, (std::vector<UiSound>{UiSound::Craft, UiSound::Click}));
    EXPECT_EQ(uiSoundName(UiSound::Craft), "ui.craft");
}

// The game wraps the client's access in SoundingInventoryAccess, so every
// request has to reach the client through it: right clicking a workbench
// (takeStationUse), the workbench-in-reach check, enchanting and trading.
TEST(SoundNames, InventoryAccessForwardsStationsEnchantsAndTrades) {
    FakeAccess inner;
    std::vector<UiSound> queue;
    SoundingInventoryAccess a(inner, queue);
    EXPECT_FALSE(a.takeStationUse(0));
    inner.stationUse = world::BlockId{7};
    const std::optional<world::BlockId> used = a.takeStationUse(0);
    ASSERT_TRUE(used);
    EXPECT_EQ(*used, world::BlockId{7});
    EXPECT_FALSE(a.takeStationUse(0)) << "once";
    EXPECT_TRUE(a.stationNear(0, 7));
    EXPECT_FALSE(a.stationNear(0, 8));
    a.requestEnchant(0, 1);
    a.requestTrade(0, 2, 3);
    EXPECT_EQ(inner.enchants, 1u);
    EXPECT_EQ(inner.trades, 1u);
}

TEST(SoundNames, ScreensOpenAndClose) {
    ScreenSounds s;
    std::vector<UiSound> q;
    std::array<bool, 2> open{false, false};
    s.update(open, q);
    EXPECT_TRUE(q.empty());
    open[1] = true;
    s.update(open, q);
    EXPECT_EQ(q, std::vector<UiSound>{UiSound::Open});
    s.update(open, q);
    EXPECT_EQ(q.size(), 1u);
    open[1] = false;
    s.update(open, q);
    EXPECT_EQ(q, (std::vector<UiSound>{UiSound::Open, UiSound::Close}));
    EXPECT_EQ(uiSoundName(UiSound::Open), "ui.open");
    EXPECT_EQ(uiSoundName(UiSound::Close), "ui.close");
    EXPECT_EQ(uiSoundName(UiSound::Hover), "ui.hover");
}

// The shipped sounds.cfg and materials.cfg: every block has a material with
// its own sounds, every creature has its own voice, and every file exists.
TEST(SoundNames, ShippedSoundsCoverEveryBlockAndCreature) {
    const std::filesystem::path dir = DC_SOUNDS_DIR;
    const auto sounds = fs::readText(dir / "sounds.cfg");
    const auto materials = fs::readText(dir / "materials.cfg");
    ASSERT_TRUE(sounds && materials);
    u32 bad = 0;
    const audio::SoundBank bank = audio::SoundBank::parse(*sounds, &bad);
    EXPECT_EQ(bad, 0u);
    for (const audio::SoundCue& cue : bank.cues())
        for (const std::string& f : cue.files)
            EXPECT_TRUE(std::filesystem::is_regular_file(dir / f)) << cue.name << ": " << f;

    BlockMaterials m = BlockMaterials::parse(*materials, &bad);
    EXPECT_EQ(bad, 0u);
    world::BlockRegistry r;
    game::registerGameBlocks(r);
    m.resolve(r);
    const std::vector<std::string> names = archetypeNames(creatures::defaultCatalog());
    std::string buffer;
    for (world::BlockId id = 1; id < static_cast<world::BlockId>(r.size()); ++id) {
        EXPECT_FALSE(m.material(id).empty()) << r.info(id).name;
        for (SoundKind k : {SoundKind::BlockBreak, SoundKind::BlockPlace, SoundKind::Footstep}) {
            if (k == SoundKind::BlockBreak && r.fluid(id) != world::Fluid::None)
                continue; // fluids are never broken
            SoundEvent e;
            e.kind = k;
            e.block = id;
            const std::string_view n = soundName(e, m, names, buffer);
            const audio::SoundCue* cue = bank.resolve(n);
            ASSERT_NE(cue, nullptr) << n;
            EXPECT_EQ(cue->name, n) << r.info(id).name << " falls back";
        }
    }
    for (u16 a = 1; a < static_cast<u16>(names.size()); ++a)
        for (SoundKind k : {SoundKind::CreatureIdle, SoundKind::CreatureHurt, SoundKind::CreatureDeath}) {
            SoundEvent e;
            e.kind = k;
            e.archetype = a;
            const std::string_view n = soundName(e, m, names, buffer);
            const audio::SoundCue* cue = bank.resolve(n);
            ASSERT_NE(cue, nullptr) << n;
            EXPECT_EQ(cue->name, n) << "own voice";
        }
    for (std::string_view ui : {"ui.click", "ui.hover", "ui.open", "ui.close", "ui.craft", "ui.error", "player.hurt",
                                "combat.hit", "item.pickup", "container.open", "bow.shoot", "swim", "splash.water"})
        EXPECT_NE(bank.resolve(ui), nullptr) << ui;
}
