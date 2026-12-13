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
