#include <gtest/gtest.h>

#include <glm/gtc/constants.hpp>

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

TEST(Camera, YawWrapsWithoutChangingDirection) {
    FirstPersonCamera cam;
    cam.addLook({glm::radians(170.0f), 0.0f});
    const vec3 before = cam.forward();
    for (int i = 0; i < 1000; ++i)
        cam.addLook({glm::radians(36.0f), 0.0f}); // 100 full turns
    EXPECT_GE(cam.yaw, -glm::pi<f32>());
    EXPECT_LT(cam.yaw, glm::pi<f32>());
    EXPECT_NEAR(glm::distance(cam.forward(), before), 0.0f, 1e-3f);
    cam.addLook({-glm::radians(720.0f), 0.0f});
    EXPECT_NEAR(glm::distance(cam.forward(), before), 0.0f, 1e-3f);
}

// The crosshair pick ray must be the ray through the centre pixel of the view,
// for every aspect ratio split screen uses.
TEST(Camera, CrosshairRayMatchesScreenCentre) {
    FirstPersonCamera cam;
    cam.position = {3.0f, 70.0f, -12.0f};
    for (f32 aspect : {16.0f / 9.0f, 32.0f / 9.0f, 8.0f / 9.0f, 1.6f}) {
        for (vec2 look : {vec2(0.0f), vec2(1.0f, 0.4f), vec2(-2.5f, -1.2f), vec2(4.0f, 1.5f)}) {
            cam.yaw = 0.0f;
            cam.pitch = 0.0f;
            cam.addLook(look);
            const mat4 invViewProj = glm::inverse(cam.projectionMatrix(aspect) * cam.viewMatrix());
            // Unproject the centre of the screen at the near plane and deep in the frustum.
            const vec4 n = invViewProj * vec4(0.0f, 0.0f, 0.0f, 1.0f);
            const vec4 f = invViewProj * vec4(0.0f, 0.0f, 0.999f, 1.0f);
            const vec3 centreDir = glm::normalize(vec3(f) / f.w - vec3(n) / n.w);
            const world::Ray ray = cam.crosshairRay();
            EXPECT_EQ(ray.origin, cam.position);
            EXPECT_NEAR(glm::distance(glm::normalize(ray.direction), centreDir), 0.0f, 1e-3f)
                << "aspect " << aspect << " look " << look.x << "," << look.y;
        }
    }
}

TEST(Camera, MakeViewCarriesMatrices) {
    FirstPersonCamera cam;
    cam.position = {1.0f, 2.0f, 3.0f};
    const render::Viewport vp{0.0f, 0.5f, 1.0f, 0.5f};
    const render::View v = cam.makeView(vp, 2.0f, 320.0f);
    EXPECT_EQ(v.position, cam.position);
    EXPECT_EQ(v.viewMatrix, cam.viewMatrix());
    EXPECT_EQ(v.projMatrix, cam.projectionMatrix(2.0f));
    EXPECT_FLOAT_EQ(v.viewport.y, 0.5f);
    EXPECT_FLOAT_EQ(v.viewDistance, 320.0f);
    EXPECT_LT(v.projMatrix[1][1], 0.0f); // Vulkan Y flip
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
