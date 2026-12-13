#include <gtest/gtest.h>

#include "dc/client/camera.hpp"
#include "dc/client/client.hpp"
#include "dc/net/transport.hpp"
#include "dc/platform/window.hpp"

using namespace dc;
using namespace dc::client;

TEST(Camera, YawConvention) {
    FirstPersonCamera cam;
    const vec3 f0 = cam.forward();
    EXPECT_NEAR(f0.z, -1.0f, 1e-6f); // yaw 0 looks down -Z
    cam.yaw = glm::radians(90.0f);
    EXPECT_NEAR(cam.forward().x, -1.0f, 1e-6f); // positive yaw turns toward -X
    EXPECT_NEAR(glm::dot(cam.forward(), cam.right()), 0.0f, 1e-6f);
}

TEST(Camera, PitchIsClamped) {
    FirstPersonCamera cam;
    cam.addLook({0.0f, 10.0f});
    EXPECT_LT(cam.pitch, glm::radians(90.0f));
    EXPECT_GT(cam.forward().y, 0.99f);
}

TEST(Client, OneViewPerLocalPlayer) {
    world::BlockRegistry r;
    auto window = platform::Window::create({});
    auto renderer = render::Renderer::create(*window);
    JobSystem jobs;
    net::LoopbackNetwork net;
    ClientConfig cfg;
    cfg.localPlayerNames = {"a", "b", "c"};
    Client c({&r, renderer.get(), &jobs, net.connectClient()}, cfg);
    const auto views = c.frame(0.016f, window->inputs(), 16.0f / 9.0f);
    EXPECT_EQ(views.size(), 3u);
    EXPECT_EQ(c.localPlayerCount(), 3u);
}
