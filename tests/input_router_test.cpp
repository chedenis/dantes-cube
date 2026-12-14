#include "input_router.hpp"

#include <gtest/gtest.h>

using namespace dc;
using namespace dc::platform;
using namespace dc::platform::detail;

namespace {

constexpr f32 kDt = 1.0f / 60.0f;

// Runs one frame of events and returns the snapshots.
template <class Fn> std::span<const InputSnapshot> frame(InputRouter& r, Fn&& events, f32 dt = kDt) {
    r.beginFrame();
    events();
    r.endFrame(dt);
    return r.snapshots();
}
std::span<const InputSnapshot> frame(InputRouter& r) {
    return frame(r, [] {});
}

} // namespace

TEST(InputRouter, KeyboardMovesPlayerZero) {
    InputRouter r;
    auto s = frame(r, [&] { r.key(hid::W, true); });
    EXPECT_TRUE(s[0].connected);
    EXPECT_EQ(s[0].device, DeviceKind::KeyboardMouse);
    EXPECT_EQ(s[0].move, vec2(0.0f, 1.0f));
    EXPECT_FALSE(s[1].connected);

    s = frame(r, [&] { r.key(hid::D, true); });
    EXPECT_NEAR(glm::length(s[0].move), 1.0f, 1e-6f); // diagonal is not faster
    EXPECT_GT(s[0].move.x, 0.0f);

    s = frame(r, [&] {
        r.key(hid::W, false);
        r.key(hid::D, false);
    });
    EXPECT_EQ(s[0].move, vec2(0.0f));
}

TEST(InputRouter, MouseLookSignsAndSensitivity) {
    InputMapper::Settings st;
    st.mouseSensitivity = 0.01f;
    InputRouter r(st);
    // Mouse right turns right (negative yaw); mouse up (negative dy) looks up.
    auto s = frame(r, [&] {
        r.mouseMotion(10.0f, 0.0f);
        r.mouseMotion(5.0f, -20.0f);
    });
    EXPECT_NEAR(s[0].look.x, -0.15f, 1e-6f);
    EXPECT_NEAR(s[0].look.y, 0.2f, 1e-6f);

    s = frame(r);
    EXPECT_EQ(s[0].look, vec2(0.0f)); // deltas do not carry over

    st.invertY = true;
    r.setSettings(st);
    s = frame(r, [&] { r.mouseMotion(0.0f, -20.0f); });
    EXPECT_NEAR(s[0].look.y, -0.2f, 1e-6f);
}

TEST(InputRouter, PressedHeldReleasedEdges) {
    InputRouter r;
    auto s = frame(r, [&] { r.key(hid::Space, true); });
    EXPECT_TRUE(s[0].wasPressed(Action::Jump));
    EXPECT_TRUE(s[0].isDown(Action::Jump));

    s = frame(r, [&] { r.key(hid::Space, true); }); // OS key repeat
    EXPECT_FALSE(s[0].wasPressed(Action::Jump));
    EXPECT_TRUE(s[0].isDown(Action::Jump));

    s = frame(r, [&] { r.key(hid::Space, false); });
    EXPECT_TRUE(s[0].wasReleased(Action::Jump));
    EXPECT_FALSE(s[0].isDown(Action::Jump));

    s = frame(r);
    EXPECT_FALSE(s[0].wasReleased(Action::Jump));
}

TEST(InputRouter, TapWithinOneFrameIsNotLost) {
    InputRouter r;
    auto s = frame(r, [&] {
        r.mouseButton(MouseButton::Left, true);
        r.mouseButton(MouseButton::Left, false);
    });
    EXPECT_TRUE(s[0].wasPressed(Action::Break));
    EXPECT_TRUE(s[0].wasReleased(Action::Break));
    EXPECT_FALSE(s[0].isDown(Action::Break));
}

TEST(InputRouter, MouseButtonsAndWheel) {
    InputRouter r;
    auto s = frame(r, [&] { r.mouseButton(MouseButton::Right, true); });
    EXPECT_TRUE(s[0].wasPressed(Action::Place));

    s = frame(r, [&] { r.mouseWheel(1.0f); });
    EXPECT_TRUE(s[0].wasPressed(Action::NextItem));
    EXPECT_FALSE(s[0].isDown(Action::NextItem));

    // A high-resolution wheel steps once per whole notch.
    s = frame(r, [&] { r.mouseWheel(-0.5f); });
    EXPECT_FALSE(s[0].wasPressed(Action::PrevItem));
    s = frame(r, [&] { r.mouseWheel(-0.5f); });
    EXPECT_TRUE(s[0].wasPressed(Action::PrevItem));
}

TEST(InputRouter, FirstPadTakesPlayerZeroWhenNoKeyboardUsed) {
    InputRouter r;
    r.setKeyboardPresent(false); // Steam Deck in game mode
    EXPECT_EQ(r.gamepadAdded(7), 0u);
    EXPECT_EQ(r.gamepadAdded(9), 1u);
    auto s = frame(r);
    EXPECT_TRUE(s[0].connected);
    EXPECT_EQ(s[0].device, DeviceKind::Gamepad);
    EXPECT_TRUE(s[1].connected);
    EXPECT_FALSE(s[2].connected);
    EXPECT_EQ(r.connectedCount(), 2u);
}

TEST(InputRouter, PadsJoinAfterKeyboardPlayer) {
    InputRouter r;
    frame(r, [&] { r.key(hid::W, true); });
    EXPECT_EQ(r.gamepadAdded(1), 1u);
    EXPECT_EQ(r.gamepadAdded(2), 2u);
    EXPECT_EQ(r.gamepadAdded(3), 3u);
    EXPECT_EQ(r.gamepadAdded(4), 0u); // shares player 0 with the keyboard as a last resort
    EXPECT_EQ(r.gamepadAdded(5), std::nullopt);
    EXPECT_EQ(r.gamepadAdded(2), 2u); // duplicate add keeps its slot
    frame(r);
    EXPECT_EQ(r.connectedCount(), 4u);

    // Unplugging player 3's pad gives the waiting pad that slot.
    r.gamepadRemoved(2);
    EXPECT_EQ(r.slotOf(5), 2u);
    EXPECT_EQ(r.slotOf(2), std::nullopt);
}

TEST(InputRouter, ReconnectedPadReturnsToFreedSlot) {
    InputRouter r;
    frame(r, [&] { r.key(hid::W, true); });
    r.gamepadAdded(10);
    r.gamepadAdded(11);
    r.gamepadRemoved(10);
    auto s = frame(r);
    EXPECT_FALSE(s[1].connected);
    EXPECT_EQ(r.gamepadAdded(12), 1u);
}

TEST(InputRouter, StickMoveAndLook) {
    InputMapper::Settings st;
    st.stickDeadZone = 0.2f;
    st.stickSensitivity = 2.0f;
    InputRouter r(st);
    r.setKeyboardPresent(false);
    r.gamepadAdded(1);

    auto s = frame(
        r,
        [&] {
            r.gamepadAxis(1, PadAxis::LeftY, -1.0f); // stick pushed up = forward
            r.gamepadAxis(1, PadAxis::RightX, 1.0f); // right = turn right
        },
        0.5f);
    EXPECT_NEAR(s[0].move.y, 1.0f, 1e-6f);
    EXPECT_NEAR(s[0].move.x, 0.0f, 1e-6f);
    EXPECT_NEAR(s[0].look.x, -1.0f, 1e-5f); // 2 rad/s * 0.5 s at full deflection
    EXPECT_NEAR(s[0].look.y, 0.0f, 1e-6f);

    // Inside the dead zone nothing moves; the stick state persists across frames.
    s = frame(r, [&] {
        r.gamepadAxis(1, PadAxis::LeftY, 0.1f);
        r.gamepadAxis(1, PadAxis::RightX, -0.15f);
    });
    EXPECT_EQ(s[0].move, vec2(0.0f));
    EXPECT_EQ(s[0].look, vec2(0.0f));

    // Look response is gentler than linear part-way out.
    s = frame(r, [&] { r.gamepadAxis(1, PadAxis::RightX, 0.6f); }, 1.0f);
    EXPECT_NEAR(s[0].look.x, -2.0f * 0.5f * 0.5f, 1e-5f);
}

TEST(InputRouter, TriggersHaveHysteresis) {
    InputRouter r;
    r.setKeyboardPresent(false);
    r.gamepadAdded(1);
    auto s = frame(r, [&] { r.gamepadAxis(1, PadAxis::RightTrigger, 0.45f); });
    EXPECT_FALSE(s[0].isDown(Action::Place));
    s = frame(r, [&] { r.gamepadAxis(1, PadAxis::RightTrigger, 0.6f); });
    EXPECT_TRUE(s[0].wasPressed(Action::Place));
    s = frame(r, [&] { r.gamepadAxis(1, PadAxis::RightTrigger, 0.4f); });
    EXPECT_TRUE(s[0].isDown(Action::Place)); // still held above the release point
    s = frame(r, [&] { r.gamepadAxis(1, PadAxis::RightTrigger, 0.1f); });
    EXPECT_TRUE(s[0].wasReleased(Action::Place));

    s = frame(r, [&] { r.gamepadAxis(1, PadAxis::LeftTrigger, 1.0f); });
    EXPECT_TRUE(s[0].wasPressed(Action::Break));
}

TEST(InputRouter, PadButtonsGoToTheirOwnPlayer) {
    InputRouter r;
    frame(r, [&] { r.key(hid::W, true); });
    r.gamepadAdded(1);
    auto s = frame(r, [&] { r.gamepadButton(1, PadButton::South, true); });
    EXPECT_TRUE(s[1].wasPressed(Action::Jump));
    EXPECT_EQ(s[1].device, DeviceKind::Gamepad);
    EXPECT_FALSE(s[0].isDown(Action::Jump));
}

TEST(InputRouter, KeysWinOverStickOnSharedPlayer) {
    InputRouter r;
    r.gamepadAdded(1); // keyboard not used yet: pad joins player 0
    auto s = frame(r, [&] {
        r.gamepadAxis(1, PadAxis::LeftX, 1.0f);
        r.key(hid::S, true);
    });
    EXPECT_EQ(s[0].move, vec2(0.0f, -1.0f));
    s = frame(r, [&] { r.key(hid::S, false); });
    EXPECT_NEAR(s[0].move.x, 1.0f, 1e-6f);
}

TEST(InputRouter, UnpluggingReleasesHeldActions) {
    InputRouter r;
    r.setKeyboardPresent(false);
    r.gamepadAdded(1);
    frame(r, [&] { r.gamepadButton(1, PadButton::LeftStick, true); });
    auto s = frame(r, [&] { r.gamepadRemoved(1); });
    EXPECT_FALSE(s[0].connected);
    EXPECT_FALSE(s[0].isDown(Action::Sprint));
    EXPECT_TRUE(s[0].wasReleased(Action::Sprint));
    EXPECT_EQ(s[0].device, DeviceKind::None);
}

TEST(InputRouter, ReleaseAllOnFocusLoss) {
    InputRouter r;
    r.gamepadAdded(1);
    frame(r, [&] {
        r.key(hid::W, true);
        r.mouseButton(MouseButton::Left, true);
        r.gamepadButton(1, PadButton::South, true);
        r.gamepadAxis(1, PadAxis::RightTrigger, 1.0f);
        r.gamepadAxis(1, PadAxis::LeftX, 1.0f);
    });
    auto s = frame(r, [&] { r.releaseAll(); });
    EXPECT_EQ(s[0].move, vec2(0.0f));
    EXPECT_TRUE(s[0].down.none());
    EXPECT_TRUE(s[0].wasReleased(Action::Break));
    EXPECT_TRUE(s[0].wasReleased(Action::Jump));
    EXPECT_TRUE(s[0].wasReleased(Action::Place));

    // Keys work again afterwards.
    s = frame(r, [&] { r.key(hid::W, true); });
    EXPECT_EQ(s[0].move, vec2(0.0f, 1.0f));
}

TEST(InputRouter, Rebinding) {
    detail::Bindings b = detail::Bindings::defaults();
    b.keys[hid::Space] = Action::Count;
    b.keys[hid::C] = Action::Jump;
    InputRouter r({}, b);
    auto s = frame(r, [&] { r.key(hid::Space, true); });
    EXPECT_FALSE(s[0].isDown(Action::Jump));
    s = frame(r, [&] { r.key(hid::C, true); });
    EXPECT_TRUE(s[0].wasPressed(Action::Jump));
}

TEST(InputRouter, PublicBindingsBuildTheSameTables) {
    platform::Bindings pub = platform::Bindings::defaults();
    const detail::Bindings b = detail::Bindings::from(pub);
    EXPECT_EQ(b.keys[hid::Space], Action::Jump);
    EXPECT_EQ(b.keys[hid::Escape], Action::Pause);
    EXPECT_EQ(b.mouse[static_cast<usize>(MouseButton::Left)], Action::Break);
    EXPECT_EQ(b.pad[static_cast<usize>(PadButton::South)], Action::Jump);
    EXPECT_EQ(b.wheelUp, Action::NextItem);
    EXPECT_EQ(b.rightTrigger, Action::Place);
    EXPECT_EQ(b.moveForward, hid::W);
    // Move Jump to C and the right trigger to Break; unbind forward.
    pub.keyboardMouse[static_cast<usize>(Action::Jump)] = {platform::ControlKind::Key, hid::C};
    pub.gamepad[static_cast<usize>(Action::Place)] = {};
    pub.gamepad[static_cast<usize>(Action::Break)] = {platform::ControlKind::PadTrigger, 1};
    pub.move[0] = {};
    InputRouter r({}, detail::Bindings::from(pub));
    auto s = frame(r, [&] { r.key(hid::Space, true); });
    EXPECT_FALSE(s[0].isDown(Action::Jump));
    s = frame(r, [&] { r.key(hid::C, true); });
    EXPECT_TRUE(s[0].wasPressed(Action::Jump));
    s = frame(r, [&] { r.key(hid::W, true); });
    EXPECT_EQ(s[0].move, vec2(0.0f)) << "forward is unbound";
    r.gamepadAdded(3);
    s = frame(r, [&] { r.gamepadAxis(3, PadAxis::RightTrigger, 1.0f); });
    EXPECT_TRUE(s[1].isDown(Action::Break));
    EXPECT_FALSE(s[1].isDown(Action::Place));
}

TEST(InputRouter, LastPressedControlForRebinding) {
    InputRouter r;
    r.gamepadAdded(2);
    frame(r, [&] { r.key(hid::E, true); });
    EXPECT_EQ(r.lastPressed(), (platform::Control{platform::ControlKind::Key, hid::E}));
    frame(r, [] {});
    EXPECT_FALSE(r.lastPressed().bound()) << "only what went down this frame";
    frame(r, [&] { r.gamepadButton(2, PadButton::North, true); });
    EXPECT_EQ(r.lastPressed(), (platform::Control{platform::ControlKind::PadButton, static_cast<u16>(PadButton::North)}));
    frame(r, [&] { r.gamepadAxis(2, PadAxis::LeftTrigger, 1.0f); });
    EXPECT_EQ(r.lastPressed(), (platform::Control{platform::ControlKind::PadTrigger, 0}));
    frame(r, [&] { r.mouseWheel(-1.0f); });
    EXPECT_EQ(r.lastPressed(), (platform::Control{platform::ControlKind::MouseWheel, 1}));
    frame(r, [&] { r.key(hid::E, false); }); // releases are not presses
    EXPECT_FALSE(r.lastPressed().bound());
}

TEST(InputRouter, EmptyBindingsAreUnbound) {
    InputRouter r({}, detail::Bindings{});
    auto s = frame(r, [&] {
        r.key(hid::Space, true);
        r.mouseButton(MouseButton::Left, true);
    });
    EXPECT_TRUE(s[0].down.none());
    EXPECT_TRUE(s[0].pressed.none());
}

TEST(InputRouter, FreePointerGoesToTheKeyboardPlayerAndQDrops) {
    InputRouter r;
    r.gamepadAdded(7);
    auto s = frame(r, [&] {
        r.key(hid::Q, true);
        r.setCursor(vec2(120.0f, 45.5f));
    });
    EXPECT_TRUE(s[0].hasCursor);
    EXPECT_EQ(s[0].cursor, vec2(120.0f, 45.5f));
    EXPECT_TRUE(s[0].wasPressed(Action::Drop));
    EXPECT_FALSE(s[1].hasCursor) << "pads never get the pointer";
    s = frame(r, [&] { r.setCursor(std::nullopt); }); // captured again, or left the window
    EXPECT_FALSE(s[0].hasCursor);
}

TEST(InputRouter, DpadMovesLikeTheStick) {
    InputRouter r;
    frame(r, [&] { r.key(hid::W, true); });
    frame(r, [&] { r.key(hid::W, false); });
    r.gamepadAdded(1);
    auto s = frame(r, [&] { r.gamepadButton(1, PadButton::DpadLeft, true); });
    EXPECT_EQ(s[1].move, vec2(-1.0f, 0.0f));
    EXPECT_EQ(s[1].device, DeviceKind::Gamepad);
    s = frame(r, [&] {
        r.gamepadButton(1, PadButton::DpadLeft, false);
        r.gamepadButton(1, PadButton::DpadUp, true);
    });
    EXPECT_EQ(s[1].move, vec2(0.0f, 1.0f));
}
