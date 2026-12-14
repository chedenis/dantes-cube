#include <gtest/gtest.h>

#include "dc/platform/input.hpp"
#include "dc/platform/window.hpp"

using namespace dc;
using namespace dc::platform;

TEST(Input, DeadZone) {
    EXPECT_EQ(InputMapper::applyDeadZone({0.1f, 0.0f}, 0.15f), vec2(0.0f));
    const vec2 full = InputMapper::applyDeadZone({1.0f, 0.0f}, 0.15f);
    EXPECT_NEAR(full.x, 1.0f, 1e-6f);
    const vec2 half = InputMapper::applyDeadZone({0.575f, 0.0f}, 0.15f);
    EXPECT_NEAR(half.x, 0.5f, 1e-5f);
}

TEST(Input, SnapshotActions) {
    InputSnapshot s;
    s.pressed.set(static_cast<size_t>(Action::Place));
    EXPECT_TRUE(s.wasPressed(Action::Place));
    EXPECT_FALSE(s.isDown(Action::Break));
}

// With DC_WITH_SDL a machine with a display (e.g. the Windows CI runner) gets a
// real window; without one, or without SDL, it gets the headless null window.
// Either way creation succeeds and every player slot has a snapshot.
TEST(Window, CreateSucceedsWithOrWithoutDisplay) {
    auto w = Window::create({});
    ASSERT_TRUE(w);
    EXPECT_EQ(w->inputs().size(), kMaxLocalPlayers);
    EXPECT_FALSE(w->pollEvents().quitRequested);
    if (w->isHeadless()) {
        EXPECT_EQ(w->connectedPlayerCount(), 0u);
        EXPECT_FALSE(w->createVulkanSurface(nullptr, nullptr));
    } else {
        EXPECT_GT(w->framebufferSize().x, 0u);
    }
}

TEST(Bindings, DefaultsBindEveryEverydayAction) {
    const Bindings b = Bindings::defaults();
    for (Action a : {Action::Jump, Action::Crouch, Action::Sprint, Action::Place, Action::Break, Action::Inventory,
                     Action::Pause, Action::NextItem, Action::PrevItem, Action::Hotbar1, Action::Hotbar9})
        EXPECT_TRUE(b.keyboardMouse[static_cast<usize>(a)].bound()) << actionName(a);
    for (Action a : {Action::Jump, Action::Place, Action::Break, Action::Inventory, Action::Pause})
        EXPECT_TRUE(b.gamepad[static_cast<usize>(a)].bound()) << actionName(a);
    for (const Control& c : b.move)
        EXPECT_EQ(c.kind, ControlKind::Key);
    // No keyboard control is bound twice by default.
    for (usize i = 0; i < kActionCount; ++i)
        for (usize j = i + 1; j < kActionCount; ++j)
            if (b.keyboardMouse[i].bound()) {
                EXPECT_NE(b.keyboardMouse[i], b.keyboardMouse[j]) << i << " " << j;
            }
}

TEST(Bindings, Names) {
    EXPECT_EQ(controlName({ControlKind::Key, 26}), "W");
    EXPECT_EQ(controlName({ControlKind::Key, 44}), "Space");
    EXPECT_EQ(controlName({ControlKind::Key, 31}), "2");
    EXPECT_EQ(controlName({ControlKind::Key, 62}), "F5");
    EXPECT_EQ(controlName({ControlKind::MouseButton, 0}), "Left Click");
    EXPECT_EQ(controlName({ControlKind::PadButton, static_cast<u16>(PadControl::South)}), "A");
    EXPECT_EQ(controlName({ControlKind::PadTrigger, 1}), "RT");
    EXPECT_EQ(controlName({}), "None");
    EXPECT_EQ(actionName(Action::Jump), "Jump");
    for (usize i = 0; i < kActionCount; ++i)
        EXPECT_NE(actionName(static_cast<Action>(i)), "?");
}

TEST(Window, SettingsDefaultsAreHarmless) {
    auto w = Window::create({});
    ASSERT_TRUE(w);
    if (!w->isHeadless())
        GTEST_SKIP() << "real window";
    w->setTextInput(true);
    EXPECT_TRUE(w->textInput().empty());
    EXPECT_FALSE(w->lastPressedControl().bound());
    w->setFullscreen(true);
    EXPECT_EQ(w->bindings().move[0], Bindings::defaults().move[0]);
}
