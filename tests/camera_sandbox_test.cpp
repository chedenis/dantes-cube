#include "debug_lines.hpp"
#include "fly_camera.hpp"

#include <gtest/gtest.h>

using namespace dc;
using namespace dc::sandbox;

namespace {

platform::InputSnapshot input(vec2 move, std::initializer_list<platform::Action> held = {}) {
    platform::InputSnapshot s;
    s.connected = true;
    s.move = move;
    for (platform::Action a : held)
        s.down.set(static_cast<usize>(a));
    return s;
}

} // namespace

TEST(FlyCamera, MovesWhereItLooks) {
    DebugFlyCamera fly;
    fly.speed = 2.0f;
    fly.update(input({0.0f, 1.0f}), 0.5f);
    EXPECT_NEAR(fly.camera.position.z, -1.0f, 1e-5f); // yaw 0 looks down -Z

    fly.camera = {};
    fly.camera.pitch = glm::radians(45.0f);
    fly.update(input({0.0f, 1.0f}), 1.0f);
    EXPECT_NEAR(fly.camera.position.y, 2.0f * glm::sin(glm::radians(45.0f)), 1e-5f);

    fly.camera = {};
    fly.update(input({1.0f, 0.0f}), 1.0f);
    EXPECT_NEAR(fly.camera.position.x, 2.0f, 1e-5f); // strafe right is +X at yaw 0
}

TEST(FlyCamera, RiseSinkSprint) {
    using platform::Action;
    DebugFlyCamera fly;
    fly.speed = 1.0f;
    fly.sprintMultiplier = 3.0f;
    fly.update(input({}, {Action::Jump}), 1.0f);
    EXPECT_NEAR(fly.camera.position.y, 1.0f, 1e-5f);
    fly.update(input({}, {Action::Crouch, Action::Sprint}), 1.0f);
    EXPECT_NEAR(fly.camera.position.y, -2.0f, 1e-5f);

    // Diagonal plus vertical is still capped at full speed.
    fly.camera = {};
    fly.update(input({1.0f, 1.0f}, {Action::Jump}), 1.0f);
    EXPECT_NEAR(glm::length(fly.camera.position), 1.0f, 1e-5f);
}

TEST(FlyCamera, AppliesLook) {
    DebugFlyCamera fly;
    platform::InputSnapshot s = input({});
    s.look = {0.25f, -0.1f};
    fly.update(s, 0.016f);
    EXPECT_FLOAT_EQ(fly.camera.yaw, 0.25f);
    EXPECT_FLOAT_EQ(fly.camera.pitch, -0.1f);
}

TEST(DebugLines, GridLineCount) {
    std::vector<DebugLine> lines;
    appendGrid(lines, 4, 1, 0.0f);
    EXPECT_EQ(lines.size(), 18u); // 9 lines each way
    appendBox(lines, vec3(0.0f), vec3(1.0f), 0xffffffffu);
    EXPECT_EQ(lines.size(), 30u);
}

TEST(DebugLines, ProjectsAndClips) {
    client::FirstPersonCamera cam;
    cam.position = {0.0f, 0.0f, 0.0f};
    const vec2 px{800.0f, 600.0f};
    const mat4 vp = cam.projectionMatrix(px.x / px.y) * cam.viewMatrix();

    // A segment straight ahead projects onto the centre pixel.
    auto s = projectLine(vp, {0.0f, 0.0f, -5.0f}, {0.0f, 0.0f, -10.0f}, px);
    ASSERT_TRUE(s);
    EXPECT_NEAR(s->first.x, 400.0f, 1e-2f);
    EXPECT_NEAR(s->first.y, 300.0f, 1e-2f);

    // Up in the world is up on screen (smaller y) with the Vulkan Y flip.
    s = projectLine(vp, {0.0f, 1.0f, -5.0f}, {0.0f, 1.0f, -6.0f}, px);
    ASSERT_TRUE(s);
    EXPECT_LT(s->first.y, 300.0f);

    // Entirely behind the camera: rejected.
    EXPECT_FALSE(projectLine(vp, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f, 5.0f}, px));

    // Crossing the near plane: clipped to finite on-screen points.
    s = projectLine(vp, {0.5f, -0.5f, 5.0f}, {0.5f, -0.5f, -5.0f}, px);
    ASSERT_TRUE(s);
    for (vec2 p : {s->first, s->second}) {
        EXPECT_GE(p.x, -1e-2f);
        EXPECT_LE(p.x, px.x + 1e-2f);
        EXPECT_GE(p.y, -1e-2f);
        EXPECT_LE(p.y, px.y + 1e-2f);
    }

    std::vector<DebugLine> grid;
    appendGrid(grid, 16, 1, -1.6f);
    std::vector<ScreenLine> out;
    projectLines(vp, grid, px, out);
    EXPECT_GT(out.size(), 0u);
    EXPECT_LT(out.size(), grid.size()); // the lines behind the camera are culled
}
